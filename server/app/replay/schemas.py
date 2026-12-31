from pydantic import BaseModel, Field


class ReplayQuery(BaseModel):
    device: str = Field(min_length=1, max_length=64)
    boot_id: str | None = Field(default=None, min_length=1, max_length=64)
    after_id: int = Field(default=0, ge=0)
    from_mono_ms: int | None = Field(default=None, ge=0)
    through_mono_ms: int | None = Field(default=None, ge=0)
    limit: int = Field(default=500, ge=1, le=2000)
