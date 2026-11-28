
UPDATE stock_ledger
SET biz_type = CASE WHEN qty > 0 THEN 'STK_CNT_IN' ELSE 'STK_CNT_OUT' END
WHERE biz_type = 'STK_CNT' AND qty <> 0;

UPDATE stock_ledger
SET biz_type = CASE WHEN qty < 0 THEN 'STK_CNT_IN_REVERSE' ELSE 'STK_CNT_OUT_REVERSE' END
WHERE biz_type = 'REVERSE' AND qty <> 0
  AND doc_id IN (SELECT id FROM doc_header WHERE doc_type = 'STK_CNT');
