from __future__ import annotations
import logging
import threading
import time
from typing import Iterable

import requests
import soco
import urllib3
from soco.groups import ZoneGroup
from ..config import settings

logger = logging.getLogger(__name__)

class SonosUnavailable(RuntimeError):
    pass

class SonosGroupNotFound(RuntimeError):
    pass

def normalize_name(value: str) -> str:
    return value.strip().casefold()

def member_names(group: ZoneGroup) -> list[str]:
    return sorted(member.player_name for member in group.members)

def group_matches(group: ZoneGroup, wanted: Iterable[str]) -> bool:
    actual = sorted(normalize_name(member.player_name) for member in group.members)
    expected = sorted(normalize_name(name) for name in wanted)
    return actual == expected

def command_not_sent(exc: BaseException) -> bool:
    """True when a request failed before reaching the speaker (connect error).

    Only then is it safe to repeat a command: a read timeout or a dropped
    connection may come after the speaker already applied it.
    """
    if isinstance(exc, requests.exceptions.ConnectTimeout):
        return True
    if isinstance(exc, requests.exceptions.ConnectionError) and exc.args:
        reason = getattr(exc.args[0], "reason", exc.args[0])
        # NewConnectionError (refused, unreachable) subclasses ConnectTimeoutError.
        return isinstance(reason, urllib3.exceptions.ConnectTimeoutError)
    return False

class SonosController:
    def __init__(self) -> None:
        self._lock = threading.RLock()
        self._cached_group: ZoneGroup | None = None
        self._cached_at = 0.0
        self._last_speakers: list[str] = []
        self._last_groups: list[list[str]] = []
        self._refreshing = False

    def _discover_groups(self) -> tuple[list, list[ZoneGroup]]:
        logger.info("Discovering Sonos devices")
        devices = soco.discover(timeout=settings.discovery_timeout) or set()
        if not devices:
            self._last_speakers = []
            self._last_groups = []
            raise SonosUnavailable("No Sonos speakers discovered")

        self._last_speakers = sorted({device.player_name for device in devices})
        groups_by_uid: dict[str, ZoneGroup] = {}
        for device in devices:
            groups_by_uid[device.group.uid] = device.group
        groups = list(groups_by_uid.values())
        self._last_groups = sorted(member_names(group) for group in groups)
        return list(devices), groups

    def discover(self) -> dict:
        with self._lock:
            self._cached_group = None
            self._cached_at = 0.0
            _, groups = self._discover_groups()
            target = next(
                (g for g in groups if group_matches(g, settings.group_members)),
                None,
            )
            if target:
                self._cached_group = target
                self._cached_at = time.monotonic()
            return {
                "speakers": self._last_speakers,
                "groups": self._last_groups,
                "target_group_found": target is not None,
            }

    def _find_target(self) -> ZoneGroup | None:
        _, groups = self._discover_groups()
        return next(
            (g for g in groups if group_matches(g, settings.group_members)),
            None,
        )

    def _resolve_group(self, force: bool = False) -> ZoneGroup:
        cached = self._cached_group
        if not force and cached is not None:
            # An expired cache is still served; discovery (SSDP plus topology
            # queries) runs in the background so requests stay fast.
            if time.monotonic() - self._cached_at >= settings.group_cache_seconds:
                self._refresh_in_background()
            return cached

        group = self._find_target()
        if group is None:
            self._cached_group = None
            self._cached_at = 0.0
            raise SonosGroupNotFound(
                "Configured group not found. Expected members: "
                + ", ".join(settings.group_members)
            )

        self._cached_group = group
        self._cached_at = time.monotonic()
        logger.info("Target Sonos group resolved: %s", group.label)
        return group

    def _refresh_in_background(self) -> None:
        with self._lock:
            if self._refreshing:
                return
            self._refreshing = True
        threading.Thread(target=self._refresh, name="sonos-refresh", daemon=True).start()

    def _refresh(self) -> None:
        try:
            group = self._find_target()
        except Exception as exc:
            # Keep the cached group; the next expired request tries again.
            logger.warning("Background Sonos rediscovery failed: %s", exc)
            group = self._cached_group
        else:
            if group is None:
                logger.warning("Target Sonos group no longer exists")
        with self._lock:
            self._cached_group = group
            self._cached_at = time.monotonic() if group is not None else 0.0
            self._refreshing = False

    def _with_retry(self, operation, *, idempotent: bool = False):
        """Run an operation on the group, rediscovering once if it fails.

        Commands are only repeated when they cannot have reached the speaker;
        reads (idempotent=True) are repeated after any error. Errors from the
        rediscovery itself (group not found, no speakers) are raised as is.
        """
        try:
            return operation(self._resolve_group())
        except (SonosUnavailable, SonosGroupNotFound):
            raise
        except Exception as first_error:
            if not idempotent and not command_not_sent(first_error):
                raise
            logger.warning("Sonos operation failed; rediscovering once: %s", first_error)
            self._cached_group = None
            self._cached_at = 0.0
            group = self._resolve_group(force=True)
            try:
                return operation(group)
            except Exception:
                raise first_error

    def get_status(self) -> dict:
        def op(group: ZoneGroup) -> dict:
            transport = group.coordinator.get_current_transport_info()
            return {
                "connected": True,
                "group_found": True,
                "group_name": group.short_label or group.label,
                "members": member_names(group),
                "volume": int(group.volume),
                "muted": bool(group.mute),
                "playback": transport.get("current_transport_state", "UNKNOWN") or "UNKNOWN",
            }
        with self._lock:
            return self._with_retry(op, idempotent=True)

    def set_relative_volume(self, delta: int) -> int:
        delta = max(-10, min(10, int(delta)))
        with self._lock:
            if delta == 0:
                return self._with_retry(lambda g: int(g.volume), idempotent=True)
            value = self._with_retry(lambda g: int(g.set_relative_volume(delta)))
            logger.info("Relative group volume %+d -> %d", delta, value)
            return value

    def set_volume(self, volume: int) -> int:
        volume = max(0, min(100, int(volume)))
        def op(group: ZoneGroup) -> int:
            group.volume = volume
            return volume
        with self._lock:
            return self._with_retry(op)

    def toggle_mute(self) -> bool:
        def op(group: ZoneGroup) -> bool:
            muted = not bool(group.mute)
            group.mute = muted
            return muted
        with self._lock:
            return self._with_retry(op)

    def toggle_playback(self) -> str:
        def op(group: ZoneGroup) -> str:
            coordinator = group.coordinator
            current = coordinator.get_current_transport_info().get(
                "current_transport_state", "UNKNOWN"
            )
            if current in {"PLAYING", "TRANSITIONING"}:
                coordinator.pause()
                return "PAUSED_PLAYBACK"
            coordinator.play()
            return "PLAYING"
        with self._lock:
            return self._with_retry(op)

    def set_mute(self, muted: bool) -> bool:
        """Set the group mute state. Idempotent, for dashboards and automations."""
        def op(group: ZoneGroup) -> bool:
            group.mute = bool(muted)
            return bool(muted)
        with self._lock:
            # Setting a fixed state can safely be repeated after any error.
            value = self._with_retry(op, idempotent=True)
            logger.info("Group mute set to %s", value)
            return value

    def play(self) -> str:
        """Start playback unless it is already playing. Idempotent."""
        def op(group: ZoneGroup) -> str:
            coordinator = group.coordinator
            current = coordinator.get_current_transport_info().get(
                "current_transport_state", "UNKNOWN"
            )
            if current in {"PLAYING", "TRANSITIONING"}:
                return current
            coordinator.play()
            return "PLAYING"
        with self._lock:
            return self._with_retry(op, idempotent=True)

    def pause(self) -> str:
        """Pause playback if it is playing; otherwise leave it as is. Idempotent."""
        def op(group: ZoneGroup) -> str:
            coordinator = group.coordinator
            current = coordinator.get_current_transport_info().get(
                "current_transport_state", "UNKNOWN"
            ) or "UNKNOWN"
            if current not in {"PLAYING", "TRANSITIONING"}:
                return current
            coordinator.pause()
            return "PAUSED_PLAYBACK"
        with self._lock:
            return self._with_retry(op, idempotent=True)

controller = SonosController()
