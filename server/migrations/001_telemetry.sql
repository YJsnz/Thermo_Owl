PRAGMA foreign_keys = ON;

CREATE TABLE IF NOT EXISTS devices (
    device TEXT PRIMARY KEY,
    boot_id TEXT NOT NULL,
    last_seen_utc TEXT NOT NULL,
    last_message_type TEXT NOT NULL,
    last_seq INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS events (
    event_id INTEGER PRIMARY KEY AUTOINCREMENT,
    message_type TEXT NOT NULL,
    device TEXT NOT NULL,
    boot_id TEXT NOT NULL,
    seq INTEGER NOT NULL,
    t_mono_ms INTEGER NOT NULL,
    received_utc TEXT NOT NULL,
    payload_json TEXT NOT NULL,
    UNIQUE(device, boot_id, message_type, seq)
);
CREATE INDEX IF NOT EXISTS idx_events_device_cursor ON events(device, event_id);
CREATE INDEX IF NOT EXISTS idx_events_device_time ON events(device, received_utc);

CREATE TABLE IF NOT EXISTS env_samples (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device TEXT NOT NULL,
    boot_id TEXT NOT NULL,
    seq INTEGER NOT NULL,
    t_mono_ms INTEGER NOT NULL,
    received_utc TEXT NOT NULL,
    kind TEXT NOT NULL,
    value INTEGER NOT NULL,
    unit TEXT NOT NULL,
    flags INTEGER NOT NULL,
    event_id INTEGER NOT NULL REFERENCES events(event_id),
    UNIQUE(device, boot_id, seq)
);
CREATE INDEX IF NOT EXISTS idx_env_device_time ON env_samples(device, received_utc, id);
CREATE INDEX IF NOT EXISTS idx_env_device_mono ON env_samples(device, boot_id, t_mono_ms, seq);

CREATE TABLE IF NOT EXISTS point_samples (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device TEXT NOT NULL,
    boot_id TEXT NOT NULL,
    seq INTEGER NOT NULL,
    t_mono_ms INTEGER NOT NULL,
    received_utc TEXT NOT NULL,
    scan_id INTEGER NOT NULL,
    point_id INTEGER NOT NULL,
    attempt INTEGER NOT NULL,
    cal_id INTEGER NOT NULL,
    x_mm REAL NOT NULL,
    y_mm REAL NOT NULL,
    t_ms INTEGER NOT NULL,
    temperature_centi INTEGER NOT NULL,
    flags INTEGER NOT NULL,
    event_id INTEGER NOT NULL REFERENCES events(event_id),
    UNIQUE(device, boot_id, seq),
    UNIQUE(device, boot_id, scan_id, point_id, attempt)
);
CREATE INDEX IF NOT EXISTS idx_point_scan ON point_samples(device, scan_id, point_id, attempt);
CREATE INDEX IF NOT EXISTS idx_point_device_cursor ON point_samples(device, id);

CREATE TABLE IF NOT EXISTS task_traces (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device TEXT NOT NULL,
    boot_id TEXT NOT NULL,
    seq INTEGER NOT NULL,
    t_mono_ms INTEGER NOT NULL,
    received_utc TEXT NOT NULL,
    task TEXT NOT NULL,
    instance INTEGER NOT NULL,
    release_ms INTEGER NOT NULL,
    start_ms INTEGER NOT NULL,
    finish_ms INTEGER NOT NULL,
    due_ms INTEGER NOT NULL,
    wait_ms INTEGER NOT NULL,
    budget_ms INTEGER NOT NULL,
    reason TEXT NOT NULL,
    event_id INTEGER NOT NULL REFERENCES events(event_id),
    UNIQUE(device, boot_id, seq)
);

CREATE TABLE IF NOT EXISTS commands (
    device TEXT NOT NULL,
    boot_id TEXT NOT NULL,
    cmd_id TEXT NOT NULL,
    seq INTEGER NOT NULL,
    action TEXT NOT NULL,
    issued_utc TEXT NOT NULL,
    expires_utc TEXT NOT NULL,
    delivery_state TEXT NOT NULL DEFAULT 'queued',
    ack_state TEXT,
    payload_json TEXT NOT NULL,
    PRIMARY KEY(device, boot_id, cmd_id),
    UNIQUE(device, boot_id, seq)
);
CREATE INDEX IF NOT EXISTS idx_commands_state ON commands(device, boot_id, ack_state, issued_utc);

CREATE TABLE IF NOT EXISTS acknowledgements (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device TEXT NOT NULL,
    boot_id TEXT NOT NULL,
    seq INTEGER NOT NULL,
    cmd_id TEXT NOT NULL,
    state TEXT NOT NULL,
    received_utc TEXT NOT NULL,
    payload_json TEXT NOT NULL,
    UNIQUE(device, boot_id, seq)
);
