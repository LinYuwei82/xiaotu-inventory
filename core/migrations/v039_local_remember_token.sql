
CREATE TABLE local_remember_token (
  id           INTEGER PRIMARY KEY,
  token_hash   TEXT    NOT NULL,
  issued_at    TEXT    NOT NULL,
  expires_at   TEXT    NOT NULL,
  last_used_at TEXT    NOT NULL
);
CREATE UNIQUE INDEX uk_local_remember_token_hash ON local_remember_token(token_hash);
