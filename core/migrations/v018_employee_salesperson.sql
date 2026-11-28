
CREATE TABLE employee (
  id         INTEGER PRIMARY KEY,
  code       TEXT    NOT NULL,
  name       TEXT    NOT NULL,
  phone      TEXT    NOT NULL DEFAULT '',
  department TEXT    NOT NULL DEFAULT '',
  position   TEXT    NOT NULL DEFAULT '',
  user_id    INTEGER NOT NULL DEFAULT 0,
  status     INTEGER NOT NULL DEFAULT 1,
  is_deleted INTEGER NOT NULL DEFAULT 0,
  created_at TEXT    NOT NULL,
  created_by TEXT    NOT NULL DEFAULT 'system',
  updated_at TEXT    NOT NULL,
  updated_by TEXT    NOT NULL DEFAULT 'system',
  CHECK (status IN (0, 1)),
  CHECK (is_deleted IN (0, 1))
);
CREATE UNIQUE INDEX uk_employee_code ON employee(code);

ALTER TABLE doc_header ADD COLUMN salesperson_id   INTEGER NOT NULL DEFAULT 0;
ALTER TABLE doc_header ADD COLUMN salesperson_name TEXT    NOT NULL DEFAULT '';
CREATE INDEX idx_doc_header_salesperson ON doc_header(salesperson_id, doc_date);

INSERT INTO app_role_permission (role_id, permission) VALUES
  (2, 'employee.read'), (2, 'employee.write'),
  (3, 'employee.read');
