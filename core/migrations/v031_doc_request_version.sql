
ALTER TABLE doc_header ADD COLUMN request_id TEXT NOT NULL DEFAULT '';
ALTER TABLE doc_header ADD COLUMN version INTEGER NOT NULL DEFAULT 0;
CREATE UNIQUE INDEX uk_doc_header_request ON doc_header(request_id) WHERE request_id <> '';
