
ALTER TABLE ar_ap_entry ADD COLUMN opening INTEGER NOT NULL DEFAULT 0;
DROP INDEX uk_ar_ap_doc;
CREATE UNIQUE INDEX uk_ar_ap_doc ON ar_ap_entry(doc_id) WHERE doc_id > 0;
CREATE INDEX idx_ar_ap_opening ON ar_ap_entry(opening) WHERE opening = 1;
INSERT INTO app_role_permission (role_id, permission) VALUES (2, 'opening.write');
