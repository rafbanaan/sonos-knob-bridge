from __future__ import annotations
import logging
import threading
import time
from typing import Iterable

import soco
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

class SonosController:
    def __init__(self) -> None:
        self._lock = threading.RLock()
        self._cached_group: ZoneGroup | None = None
        self._cached_at = 0.0
        self._last_speakers: list[str] = []
        self._last_groups: list[list[str]] = []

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

    def _resolve_group(self, force: bool = False) -> ZoneGroup:
        now = time.monotonic()
        cache_valid = (
            not force
            and self._cached_group is not None
            and (now - self._cached_at) < settings.group_cache_seconds
        )
        if cache_valid:
            return self._cached_group

        _, groups = self._discover_groups()
        for group in groups:
            if group_matches(group, settings.group_members):
                self._cached_group = group
                self._cached_at = now
                logger.info("Target Sonos group resolved: %s", group.label)
                return group

        self._cached_group = None
        self._cached_at = 0.0
        raise SonosGroupNotFound(
            "Configured group not found. Expected members: "
            + ", ".join(settings.group_members)
        )

    def _with_retry(self, operation):
        try:
            return operation(self._resolve_group())
        except (SonosUnavailable, SonosGroupNotFound):
            raise
        except Exception as first_error:
            logger.warning("Sonos operation failed; rediscovering once: %s", first_error)
            self._cached_group = None
            self._cached_at = 0.0
            try:
                return operation(self._resolve_group(force=True))
            except Exception:
                raise first_error

    def get_status(self) -> dict:
        with self._lock:
            group = self._resolve_group()
            coordinator = group.coordinator
            transport = coordinator.get_current_transport_info()
            return {
                "connected": True,
                "group_found": True,
                "group_name": group.short_label or group.label,
                "members": member_names(group),
                "volume": int(group.volume),
                "muted": bool(group.mute),
                "playback": transport.get("current_transport_state", "UNKNOWN") or "UNKNOWN",
            }

    def set_relative_volume(self, delta: int) -> int:
        delta = max(-10, min(10, int(delta)))
        with self._lock:
            if delta == 0:
                return int(self._resolve_group().volume)
            value = self._with_retry(lambda g: int(g.set_relative_volume(delta)))
            logger.info("Relative group volume %+d -> %d", delta, value)
            return value

    def set_volume(self, volume: int) -> int:
        volume = max(0, min(100, int(volume)))
        def op(group: ZoneGroup) -> int:
            group.volume = volume
            return int(group.volume)
        with self._lock:
            return self._with_retry(op)

    def toggle_mute(self) -> bool:
        def op(group: ZoneGroup) -> bool:
            group.mute = not bool(group.mute)
            return bool(group.mute)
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

controller = SonosController()
