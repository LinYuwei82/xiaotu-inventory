
ALTER TABLE doc_header ADD COLUMN biz_category TEXT NOT NULL DEFAULT '';
UPDATE doc_header SET biz_category = 'OTHER'
WHERE doc_type IN ('OTH_IN', 'OTH_OUT') AND biz_category = '';
