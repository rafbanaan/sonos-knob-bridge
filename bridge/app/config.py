from __future__ import annotations
import os
from dataclasses import dataclass

def _env_int(name: str, default: int) -> int:
    raw = os.getenv(name, str(default)).strip()
    try:
        return int(raw)
    except ValueError as exc:
        raise RuntimeError(f"{name} must be an integer, got {raw!r}") from exc

@dataclass(frozen=True)
class Settings:
    group_members: tuple[str, ...]
    api_key: str
    discovery_timeout: int
    group_cache_seconds: int
    log_level: str

    @classmethod
    def from_env(cls) -> "Settings":
        members = tuple(
            part.strip()
            for part in os.getenv("SONOS_GROUP_MEMBERS", "").split(",")
            if part.strip()
        )
        if not members:
            raise RuntimeError(
                "SONOS_GROUP_MEMBERS is required, e.g. 'Living Room,Kitchen'"
            )
        api_key = os.getenv("SONOS_API_KEY", "").strip()
        if not api_key:
            raise RuntimeError("SONOS_API_KEY is required")
        return cls(
            group_members=members,
            api_key=api_key,
            discovery_timeout=max(1, _env_int("SONOS_DISCOVERY_TIMEOUT", 5)),
            group_cache_seconds=max(1, _env_int("SONOS_GROUP_CACHE_SECONDS", 30)),
            log_level=os.getenv("LOG_LEVEL", "INFO").upper(),
        )

settings = Settings.from_env()
