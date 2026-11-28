
CREATE TABLE stock_ledger_v40 (
  id           INTEGER PRIMARY KEY,
  doc_id       INTEGER NOT NULL,
  doc_line_id  INTEGER NOT NULL,
  biz_type     TEXT    NOT NULL,
  biz_time     TEXT    NOT NULL,
  warehouse_id INTEGER NOT NULL REFERENCES warehouse(id),
  item_id      INTEGER NOT NULL REFERENCES item(id),
  qty          INTEGER NOT NULL,
  amount_cents INTEGER NOT NULL,
  created_at   TEXT    NOT NULL,
  batch_no     TEXT    NOT NULL DEFAULT '',
  expiry_date  TEXT    NOT NULL DEFAULT '',
  CHECK (NOT (qty = 0 AND amount_cents = 0))
);
INSERT INTO stock_ledger_v40 (id, doc_id, doc_line_id, biz_type, biz_time, warehouse_id,
                              item_id, qty, amount_cents, created_at, batch_no, expiry_date)
SELECT id, doc_id, doc_line_id, biz_type, biz_time, warehouse_id,
       item_id, qty, amount_cents, created_at, batch_no, expiry_date
FROM stock_ledger;
DROP TABLE stock_ledger;
ALTER TABLE stock_ledger_v40 RENAME TO stock_ledger;
CREATE INDEX idx_stock_ledger_item_wh_time ON stock_ledger(item_id, warehouse_id, biz_time, id);
CREATE INDEX idx_stock_ledger_doc ON stock_ledger(doc_id);
CREATE UNIQUE INDEX uk_stock_ledger_doc_line ON stock_ledger(doc_line_id, biz_type);
