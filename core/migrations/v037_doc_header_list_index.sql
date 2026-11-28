
DROP INDEX IF EXISTS idx_doc_header_type_date;
CREATE INDEX IF NOT EXISTS idx_doc_header_type_date
  ON doc_header(doc_type, doc_date DESC, id DESC);
CREATE INDEX IF NOT EXISTS idx_doc_header_type_status ON doc_header(doc_type, status);
