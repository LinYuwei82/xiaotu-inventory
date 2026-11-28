
CREATE TABLE app_session (
  token_hash   TEXT    PRIMARY KEY,
  user_id      INTEGER NOT NULL REFERENCES app_user(id),
  csrf         TEXT    NOT NULL,
  created_at   TEXT    NOT NULL,
  last_seen_at TEXT    NOT NULL,
  expires_at   TEXT    NOT NULL
);
CREATE INDEX idx_app_session_user ON app_session(user_id);
CREATE INDEX idx_app_session_expires ON app_session(expires_at);
