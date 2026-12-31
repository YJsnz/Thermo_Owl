"""Application resource lifecycle."""
from __future__ import annotations

import asyncio
from contextlib import asynccontextmanager

from .mqtt.client import MqttClient
from .mqtt.ingest import MessageIngestor
from .mqtt.validation import ContractValidator
from .storage.db import Database
from .storage.repository import TelemetryRepository
from .storage.writer import SingleWriter
from .websocket import EventHub


def build_lifespan(settings, mqtt_factory=None):
    @asynccontextmanager
    async def lifespan(app):
        database = Database(settings.database_path)
        await asyncio.to_thread(database.initialize)
        writer = SingleWriter(database)
        writer.start()
        repository = TelemetryRepository(database, writer)
        hub = EventHub(asyncio.get_running_loop())
        validator = ContractValidator(allowed_devices=settings.allowed_devices)
        ingestor = MessageIngestor(validator, repository, hub.publish_from_thread)
        mqtt_client = None
        if settings.mqtt_enabled and settings.mqtt_host:
            mqtt_client = mqtt_factory(settings, ingestor) if mqtt_factory else MqttClient(settings, ingestor)
            mqtt_client.start()
        app.state.database = database
        app.state.writer = writer
        app.state.repository = repository
        app.state.event_hub = hub
        app.state.validator = validator
        app.state.ingestor = ingestor
        app.state.mqtt_client = mqtt_client
        app.state.settings = settings
        try:
            yield
        finally:
            if mqtt_client is not None:
                await asyncio.to_thread(mqtt_client.stop)
            await asyncio.to_thread(writer.stop)
    return lifespan
