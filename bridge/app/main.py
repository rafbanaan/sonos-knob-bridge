from __future__ import annotations
import logging
from fastapi import Depends, FastAPI, HTTPException

from .auth import require_api_key
from .config import settings
from .models import (
    AbsoluteVolumeRequest, DiscoveryResponse, MuteRequest, MuteResponse, PlaybackResponse,
    RelativeVolumeRequest, StatusResponse, VolumeResponse,
)
from .sonos.controller import SonosGroupNotFound, SonosUnavailable, controller

logging.basicConfig(
    level=getattr(logging, settings.log_level, logging.INFO),
    format="%(asctime)s %(levelname)s %(name)s: %(message)s",
)

app = FastAPI(title="Sonos Volume Knob Bridge", version="0.1.0")

def sonos_http_error(exc: Exception) -> HTTPException:
    if isinstance(exc, SonosGroupNotFound):
        return HTTPException(
            status_code=404,
            detail={"error": "group_not_found", "message": str(exc)},
        )
    if isinstance(exc, SonosUnavailable):
        return HTTPException(
            status_code=503,
            detail={"error": "sonos_not_found", "message": str(exc)},
        )
    return HTTPException(
        status_code=503,
        detail={"error": "sonos_error", "message": str(exc)},
    )

@app.get("/health")
def health():
    return {"status": "ok"}

@app.get("/api/v1/status", response_model=StatusResponse,
         dependencies=[Depends(require_api_key)])
def get_status():
    try:
        return controller.get_status()
    except Exception as exc:
        raise sonos_http_error(exc) from exc

@app.post("/api/v1/volume/relative", response_model=VolumeResponse,
          dependencies=[Depends(require_api_key)])
def relative_volume(request: RelativeVolumeRequest):
    try:
        return {"volume": controller.set_relative_volume(request.delta)}
    except Exception as exc:
        raise sonos_http_error(exc) from exc

@app.put("/api/v1/volume", response_model=VolumeResponse,
         dependencies=[Depends(require_api_key)])
def absolute_volume(request: AbsoluteVolumeRequest):
    try:
        return {"volume": controller.set_volume(request.volume)}
    except Exception as exc:
        raise sonos_http_error(exc) from exc

@app.post("/api/v1/mute/toggle", response_model=MuteResponse,
          dependencies=[Depends(require_api_key)])
def mute_toggle():
    try:
        return {"muted": controller.toggle_mute()}
    except Exception as exc:
        raise sonos_http_error(exc) from exc

@app.post("/api/v1/playback/toggle", response_model=PlaybackResponse,
          dependencies=[Depends(require_api_key)])
def playback_toggle():
    try:
        return {"playback": controller.toggle_playback()}
    except Exception as exc:
        raise sonos_http_error(exc) from exc

# Explicit, idempotent versions of the toggles. The knob uses the toggles;
# Home Assistant and other automations use these so that sending "pause"
# twice never starts playback again.

@app.put("/api/v1/mute", response_model=MuteResponse,
         dependencies=[Depends(require_api_key)])
def mute_set(request: MuteRequest):
    try:
        return {"muted": controller.set_mute(request.muted)}
    except Exception as exc:
        raise sonos_http_error(exc) from exc

@app.post("/api/v1/playback/play", response_model=PlaybackResponse,
          dependencies=[Depends(require_api_key)])
def playback_play():
    try:
        return {"playback": controller.play()}
    except Exception as exc:
        raise sonos_http_error(exc) from exc

@app.post("/api/v1/playback/pause", response_model=PlaybackResponse,
          dependencies=[Depends(require_api_key)])
def playback_pause():
    try:
        return {"playback": controller.pause()}
    except Exception as exc:
        raise sonos_http_error(exc) from exc

@app.post("/api/v1/discover", response_model=DiscoveryResponse,
          dependencies=[Depends(require_api_key)])
def discover():
    try:
        return controller.discover()
    except Exception as exc:
        raise sonos_http_error(exc) from exc
