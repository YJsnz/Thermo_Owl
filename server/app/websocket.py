"""Thread-safe event fanout for live clients; REST cursors provide gap recovery."""
from __future__ import annotations

import asyncio
import itertools


class EventHub:
    def __init__(self, loop: asyncio.AbstractEventLoop, queue_size: int = 512):
        self.loop = loop
        self.queue_size = queue_size
        self._ids = itertools.count(1)
        self._queues: dict[int, asyncio.Queue] = {}

    def subscribe(self) -> tuple[int, asyncio.Queue]:
        token = next(self._ids)
        queue = asyncio.Queue(maxsize=self.queue_size)
        self._queues[token] = queue
        return token, queue

    def unsubscribe(self, token: int) -> None:
        self._queues.pop(token, None)

    def publish_from_thread(self, event: dict) -> None:
        self.loop.call_soon_threadsafe(self._publish, event)

    def _publish(self, event: dict) -> None:
        for queue in tuple(self._queues.values()):
            if queue.full():
                try:
                    queue.get_nowait()
                except asyncio.QueueEmpty:
                    pass
            queue.put_nowait(event)
