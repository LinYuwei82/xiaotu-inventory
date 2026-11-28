
CREATE TABLE app_setting (
  key        TEXT PRIMARY KEY,
  value      TEXT NOT NULL DEFAULT '',
  updated_at TEXT NOT NULL,
  updated_by TEXT NOT NULL DEFAULT 'system'
);

INSERT INTO app_setting (key, value, updated_at, updated_by) VALUES
  ('company_name',    '', datetime('now', 'localtime'), 'system'),
  ('company_phone',   '', datetime('now', 'localtime'), 'system'),
  ('company_address', '', datetime('now', 'localtime'), 'system');

INSERT INTO app_role_permission (role_id, permission) VALUES
  (2, 'setting.read'), (2, 'setting.write'), (3, 'setting.read');
