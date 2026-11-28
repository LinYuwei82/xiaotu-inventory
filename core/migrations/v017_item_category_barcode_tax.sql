
CREATE TABLE item_category (
  id         INTEGER PRIMARY KEY,
  parent_id  INTEGER NOT NULL DEFAULT 0,
  name       TEXT    NOT NULL,
  path       TEXT    NOT NULL,
  sort_order INTEGER NOT NULL DEFAULT 0,
  status     INTEGER NOT NULL DEFAULT 1,
  is_deleted INTEGER NOT NULL DEFAULT 0,
  created_at TEXT    NOT NULL,
  created_by TEXT    NOT NULL DEFAULT 'system',
  updated_at TEXT    NOT NULL,
  updated_by TEXT    NOT NULL DEFAULT 'system',
  CHECK (status IN (0, 1)),
  CHECK (is_deleted IN (0, 1))
);
CREATE UNIQUE INDEX uk_item_category_sibling ON item_category(parent_id, name)
  WHERE is_deleted = 0;
CREATE INDEX idx_item_category_path ON item_category(path);

ALTER TABLE item ADD COLUMN category_id INTEGER NOT NULL DEFAULT 0;
ALTER TABLE item ADD COLUMN tax_rate_bp INTEGER NOT NULL DEFAULT 0;
ALTER TABLE item ADD COLUMN barcode TEXT NOT NULL DEFAULT '';
CREATE UNIQUE INDEX uk_item_barcode ON item(barcode) WHERE barcode <> '';

CREATE TABLE item_barcode (
  id         INTEGER PRIMARY KEY,
  item_id    INTEGER NOT NULL REFERENCES item(id),
  barcode    TEXT    NOT NULL,
  is_primary INTEGER NOT NULL DEFAULT 1,
  created_at TEXT    NOT NULL,
  CHECK (is_primary IN (0, 1))
);
CREATE UNIQUE INDEX uk_item_barcode_code ON item_barcode(barcode);
CREATE UNIQUE INDEX uk_item_barcode_item ON item_barcode(item_id);
