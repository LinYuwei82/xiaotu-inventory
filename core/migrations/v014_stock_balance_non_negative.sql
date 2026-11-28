
CREATE TRIGGER trg_stock_balance_non_negative_insert
BEFORE INSERT ON stock_balance
WHEN NEW.qty < 0 OR NEW.amount_cents < 0
BEGIN
  SELECT RAISE(ABORT, '结存数量和金额不能为负');
END;

CREATE TRIGGER trg_stock_balance_non_negative_update
BEFORE UPDATE OF qty, amount_cents ON stock_balance
WHEN NEW.qty < 0 OR NEW.amount_cents < 0
BEGIN
  SELECT RAISE(ABORT, '结存数量和金额不能为负');
END;
