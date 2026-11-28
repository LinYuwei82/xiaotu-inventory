
INSERT INTO app_setting (key, value, updated_at, updated_by) VALUES
  ('session_idle_minutes', '30', datetime('now', 'localtime'), 'system'),
  ('session_absolute_hours', '12', datetime('now', 'localtime'), 'system');
