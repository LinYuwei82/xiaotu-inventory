
DROP INDEX uk_item_barcode_item;
CREATE INDEX idx_item_barcode_item ON item_barcode(item_id);
