from __future__ import annotations

from pydantic_settings import BaseSettings, SettingsConfigDict


class Settings(BaseSettings):
    model_config = SettingsConfigDict(env_prefix="BUBSTAL_", extra="ignore")

    host: str = "0.0.0.0"
    port: int = 8787

    jwt_secret: str = "bubstal-dev-secret-change-me-32bytes"
    jwt_algorithm: str = "HS256"
    allow_dev_token: bool = True
    ticket_ttl_sec: int = 30

    viewport_width: int = 1280
    viewport_height: int = 800

    browser_backend: str = "synthetic"  # "synthetic" | "cdp"
    initial_url: str = "https://example.com"
    cdp_headless: bool = True
    cdp_screencast_quality: int = 85

    delta_pixel_diff_threshold: int = 8
    delta_min_changed_pixels: int = 4
    delta_mad_threshold: float = 2.0
    delta_max_rects: int = 8
    delta_full_fallback_ratio: float = 0.55
    in_flight_ack_timeout_sec: float = 0.5
    idle_noop_interval_sec: float = 20.0
    max_fps: float = 15.0
