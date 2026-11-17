from pydantic import BaseModel, Field

class RelativeVolumeRequest(BaseModel):
    delta: int = Field(ge=-10, le=10)

class AbsoluteVolumeRequest(BaseModel):
    volume: int = Field(ge=0, le=100)

class StatusResponse(BaseModel):
    connected: bool
    group_found: bool
    group_name: str
    members: list[str]
    volume: int | None
    muted: bool | None
    playback: str

class VolumeResponse(BaseModel):
    volume: int

class MuteRequest(BaseModel):
    muted: bool

class MuteResponse(BaseModel):
    muted: bool

class PlaybackResponse(BaseModel):
    playback: str

class DiscoveryResponse(BaseModel):
    speakers: list[str]
    groups: list[list[str]]
    target_group_found: bool
