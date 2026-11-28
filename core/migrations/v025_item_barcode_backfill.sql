
INSERT INTO item_barcode (item_id, barcode, is_primary, created_at)
SELECT i.id, i.barcode, 1, datetime('now', 'localtime')
FROM item i
WHERE i.barcode <> ''
  AND NOT EXISTS (SELECT 1 FROM item_barcode b WHERE b.item_id = i.id);
