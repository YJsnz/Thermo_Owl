from fastapi import APIRouter, Request

router = APIRouter()


@router.get("/health")
def health(request: Request):
    return {"ok": True, "mqtt_configured": bool(request.app.state.settings.mqtt_host), "mqtt_connected": bool(getattr(request.app.state.mqtt_client, "connected", None) and request.app.state.mqtt_client.connected.is_set())}
