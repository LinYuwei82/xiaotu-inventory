
CREATE TABLE partner_merge_log (
  id                 INTEGER PRIMARY KEY,
  target_partner_id  INTEGER NOT NULL,
  target_code        TEXT    NOT NULL DEFAULT '',
  target_name        TEXT    NOT NULL DEFAULT '',
  target_is_customer INTEGER NOT NULL DEFAULT 0,
  target_is_supplier INTEGER NOT NULL DEFAULT 0,
  target_snapshot    TEXT    NOT NULL DEFAULT '{}',
  source_ids         TEXT    NOT NULL DEFAULT '[]',
  sources_snapshot   TEXT    NOT NULL DEFAULT '[]',
  moved_maps         TEXT    NOT NULL DEFAULT '[]',
  source_keys        TEXT    NOT NULL DEFAULT '[]',
  ledger_mark        INTEGER NOT NULL DEFAULT 0,
  settlement_mark    INTEGER NOT NULL DEFAULT 0,
  actor              TEXT    NOT NULL,
  created_at         TEXT    NOT NULL,
  can_undo           INTEGER NOT NULL DEFAULT 1,
  undo_reason        TEXT    NOT NULL DEFAULT '',
  undone_at          TEXT    NOT NULL DEFAULT '',
  undone_by          TEXT    NOT NULL DEFAULT '',
  CHECK (can_undo IN (0, 1))
);
CREATE INDEX idx_partner_merge_target ON partner_merge_log(target_partner_id);
CREATE INDEX idx_partner_merge_created ON partner_merge_log(created_at);
