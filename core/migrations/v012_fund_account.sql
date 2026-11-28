
CREATE TABLE fund_account (
  id            INTEGER PRIMARY KEY,
  code          TEXT    NOT NULL,
  name          TEXT    NOT NULL,
  kind          TEXT    NOT NULL,
  account_no    TEXT    NOT NULL DEFAULT '',
  bank_name     TEXT    NOT NULL DEFAULT '',
  opening_cents INTEGER NOT NULL DEFAULT 0,
  sort_order    INTEGER NOT NULL DEFAULT 0,
  status        INTEGER NOT NULL DEFAULT 1,
  is_deleted    INTEGER NOT NULL DEFAULT 0,
  created_at    TEXT    NOT NULL,
  created_by    TEXT    NOT NULL DEFAULT 'system',
  updated_at    TEXT    NOT NULL,
  updated_by    TEXT    NOT NULL DEFAULT 'system',
  CHECK (kind IN ('CASH', 'BANK', 'WECHAT', 'ALIPAY', 'OTHER')),
  CHECK (status IN (0, 1)),
  CHECK (is_deleted IN (0, 1))
);
CREATE UNIQUE INDEX uk_fund_account_code ON fund_account(code);
CREATE UNIQUE INDEX uk_fund_account_name ON fund_account(name);
CREATE INDEX idx_fund_account_sort ON fund_account(sort_order, id);

-- 已被收付款单引用的账户只能停用，不能删除，避免历史资金流水失去归属。
CREATE TRIGGER trg_fund_account_delete_guard
BEFORE UPDATE OF is_deleted ON fund_account
WHEN NEW.is_deleted = 1 AND OLD.is_deleted = 0
 AND EXISTS (SELECT 1 FROM settlement WHERE account_id = OLD.id)
BEGIN
  SELECT RAISE(ABORT, '账户已被收付款单引用，只能停用');
END;

ALTER TABLE settlement ADD COLUMN account_id INTEGER NOT NULL DEFAULT 0;
ALTER TABLE settlement ADD COLUMN method     TEXT    NOT NULL DEFAULT '';
ALTER TABLE settlement ADD COLUMN operator   TEXT    NOT NULL DEFAULT '';
CREATE INDEX idx_settlement_account_date ON settlement(account_id, settled_on, id);
