
ALTER TABLE customer ADD COLUMN tax_no TEXT NOT NULL DEFAULT '';
ALTER TABLE customer ADD COLUMN credit_limit_cents INTEGER NOT NULL DEFAULT 0;
ALTER TABLE supplier ADD COLUMN tax_no TEXT NOT NULL DEFAULT '';
CREATE INDEX idx_customer_tax_no ON customer(tax_no) WHERE tax_no <> '';
CREATE INDEX idx_supplier_tax_no ON supplier(tax_no) WHERE tax_no <> '';
