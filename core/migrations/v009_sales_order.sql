
ALTER TABLE doc_header ADD COLUMN order_status TEXT NOT NULL DEFAULT '';
ALTER TABLE doc_line ADD COLUMN converted_qty INTEGER NOT NULL DEFAULT 0;
ALTER TABLE doc_line ADD COLUMN source_order_line_id INTEGER NOT NULL DEFAULT 0;
CREATE INDEX idx_doc_line_source_order ON doc_line(source_order_line_id);
