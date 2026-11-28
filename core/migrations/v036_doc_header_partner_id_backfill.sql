
WITH RECURSIVE merge_chain(src_id, root_id) AS (
  SELECT id, id FROM partner WHERE merged_into = 0
  UNION ALL
  SELECT p.id, m.root_id FROM partner p JOIN merge_chain m ON p.merged_into = m.src_id
),
target(row_id, partner_id) AS (
  SELECT h.id, mc.root_id
  FROM doc_header h
  JOIN partner p ON p.id = h.customer_id AND p.is_customer = 1
  JOIN merge_chain mc ON mc.src_id = p.id
  WHERE h.partner_id = 0 AND h.customer_id > 0
)
UPDATE doc_header
SET partner_id = (SELECT t.partner_id FROM target t WHERE t.row_id = doc_header.id)
WHERE id IN (SELECT row_id FROM target);
