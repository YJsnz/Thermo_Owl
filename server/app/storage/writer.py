"""Single-owner SQLite writer with bounded transaction batches."""
from __future__ import annotations

import queue
import threading
from concurrent.futures import Future
from dataclasses import dataclass
from typing import Callable, Any

from .db import Database


@dataclass
class _Write:
    operation: Callable[[Any], Any]
    future: Future


class SingleWriter:
    def __init__(self, database: Database, batch_size: int = 64):
        self.database = database
        self.batch_size = max(1, batch_size)
        self._queue: queue.Queue[_Write | None] = queue.Queue()
        self._thread: threading.Thread | None = None
        self._closed = False

    def start(self) -> None:
        if self._thread and self._thread.is_alive():
            return
        self._closed = False
        self._thread = threading.Thread(target=self._run, name="thermo-sqlite-writer", daemon=False)
        self._thread.start()

    def submit(self, operation: Callable[[Any], Any], timeout: float = 10.0) -> Any:
        if self._closed or not self._thread or not self._thread.is_alive():
            raise RuntimeError("SQLite writer is not running")
        future: Future = Future()
        self._queue.put(_Write(operation, future))
        return future.result(timeout=timeout)

    def _run(self) -> None:
        conn = self.database.connect()
        try:
            while True:
                item = self._queue.get()
                if item is None:
                    self._queue.task_done()
                    break
                batch = [item]
                stop_after = False
                while len(batch) < self.batch_size:
                    try:
                        next_item = self._queue.get_nowait()
                    except queue.Empty:
                        break
                    if next_item is None:
                        self._queue.task_done()
                        stop_after = True
                        break
                    batch.append(next_item)
                try:
                    conn.execute("BEGIN IMMEDIATE")
                    results = [entry.operation(conn) for entry in batch]
                    conn.commit()
                    for entry, result in zip(batch, results):
                        entry.future.set_result(result)
                except Exception as exc:
                    conn.rollback()
                    for entry in batch:
                        entry.future.set_exception(exc)
                finally:
                    for _ in batch:
                        self._queue.task_done()
                if stop_after:
                    break
        finally:
            conn.close()

    def stop(self, timeout: float = 10.0) -> None:
        if self._thread and self._thread.is_alive():
            self._closed = True
            self._queue.put(None)
            self._thread.join(timeout)
            if self._thread.is_alive():
                raise TimeoutError("SQLite writer did not stop")
        self._thread = None
