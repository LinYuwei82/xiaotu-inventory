
INSERT INTO app_setting (key, value, updated_at, updated_by) VALUES
  ('allow_negative_stock', '0', datetime('now', 'localtime'), 'system');

DROP TRIGGER trg_stock_balance_non_negative_insert;
DROP TRIGGER trg_stock_balance_non_negative_update;

CREATE TRIGGER trg_stock_balance_non_negative_insert
BEFORE INSERT ON stock_balance
WHEN (NEW.qty < 0 OR NEW.amount_cents < 0)
 AND COALESCE((SELECT value FROM app_setting WHERE key = 'allow_negative_stock'), '0') <> '1'
BEGIN
  SELECT RAISE(ABORT, '结存数量和金额不能为负');
END;

CREATE TRIGGER trg_stock_balance_non_negative_update
BEFORE UPDATE OF qty, amount_cents ON stock_balance
WHEN (NEW.qty < 0 OR NEW.amount_cents < 0)
 AND COALESCE((SELECT value FROM app_setting WHERE key = 'allow_negative_stock'), '0') <> '1'
BEGIN
  SELECT RAISE(ABORT, '结存数量和金额不能为负');
END;
