-- SPDX-License-Identifier: GPL-3.0-or-later
-- Install once as the NOLOGIN owner. The local game passes an ordered list
-- of descriptors, never a SQL program, a default expression or a role.
BEGIN;
CREATE FUNCTION goldcraft_inventory.scenario_fields(p_ledger uuid, p_fields text[], p_apply boolean)
RETURNS uuid LANGUAGE plpgsql VOLATILE SECURITY DEFINER
SET search_path = pg_catalog, pg_temp AS $fields$
DECLARE
    actual uuid;
    history text[] := '{}';
    field text;
    parts text[];
    field_key text;
    seen text[] := '{}';
    target regclass;
    field_type regtype;
    position_no integer := 0;
    recorded boolean;
    metadata boolean;
    attr record;
BEGIN
    IF p_apply IS NULL OR p_ledger IS NULL OR p_fields IS NULL
       OR array_ndims(p_fields) IS DISTINCT FROM 1 OR array_lower(p_fields,1) <> 1
       OR cardinality(p_fields) NOT BETWEEN 1 AND 64 OR pg_column_size(p_fields) > 8192
       OR p_fields[1] IS DISTINCT FROM 'account.scenario_started.bool' THEN
        RAISE EXCEPTION 'Invalid field manifest' USING ERRCODE='GC001';
    END IF;

    -- Serialize cold starts. Read the current catalog after obtaining the
    -- transaction lock, including when another server just finished upgrading.
    IF p_apply THEN PERFORM pg_advisory_xact_lock(18241922,135); END IF;
    actual := goldcraft_inventory.scenario_ledger();
    IF actual IS NULL THEN
        RAISE EXCEPTION 'Invalid scenario catalog' USING ERRCODE='GC001';
    END IF;
    IF p_ledger <> actual THEN RETURN actual; END IF;

    SELECT atttypid='text[]'::regtype AND attndims=1 AND attnotnull AND attgenerated='' AND attidentity=''
      INTO metadata FROM pg_attribute
      WHERE attrelid='goldcraft_inventory.schema_version'::regclass
        AND attname='mp_fields' AND attnum>0 AND NOT attisdropped;
    IF FOUND THEN
        IF NOT metadata THEN RAISE EXCEPTION 'Invalid field registry' USING ERRCODE='GC001'; END IF;
        SELECT mp_fields INTO STRICT history FROM goldcraft_inventory.schema_version WHERE singleton;
        IF array_ndims(history) IS DISTINCT FROM 1 OR array_lower(history,1) <> 1
           OR cardinality(history)>cardinality(p_fields)
           OR history IS DISTINCT FROM p_fields[1:cardinality(history)] THEN
            RAISE EXCEPTION 'Field revision mismatch' USING ERRCODE='GC001';
        END IF;
    ELSIF p_apply THEN
        ALTER TABLE goldcraft_inventory.schema_version
            ADD COLUMN mp_fields text[] NOT NULL DEFAULT '{}';
    END IF;

    FOREACH field IN ARRAY p_fields LOOP
        position_no := position_no + 1;
        recorded := position_no <= cardinality(history);
        IF field IS NULL OR (position_no > 1 AND field COLLATE "C" !~
            '^(account|item|event)[.]mp_[a-z][a-z0-9_]{0,43}[.](int4|int8|bool|text|uuid|timestamptz)$') THEN
            RAISE EXCEPTION 'Invalid field descriptor' USING ERRCODE='GC001';
        END IF;
        parts := string_to_array(field,'.');
        -- A preview cannot rely on the ADD COLUMN from an earlier iteration.
        -- Reject both repeated descriptors and two types for the same column.
        field_key := parts[1] || '.' || parts[2];
        IF field_key=ANY(seen) THEN
            RAISE EXCEPTION 'Duplicate field' USING ERRCODE='GC001';
        END IF;
        seen := array_append(seen,field_key);
        target := format('goldcraft_inventory.%I',parts[1])::regclass;
        field_type := format('pg_catalog.%I',parts[3])::regtype;
        SELECT a.atttypid,a.attnotnull,a.atthasdef,a.atttypmod,a.attidentity,a.attgenerated,
               pg_get_expr(d.adbin,d.adrelid) AS initial
          INTO attr FROM pg_attribute a
          LEFT JOIN pg_attrdef d ON d.adrelid=a.attrelid AND d.adnum=a.attnum
          WHERE a.attrelid=target AND a.attname=parts[2] AND a.attnum>0 AND NOT a.attisdropped;
        IF FOUND THEN
            -- The first entry predates the registry. Do not recreate it if
            -- lost: resetting it could repeat the initial inventory grant.
            IF (NOT recorded AND position_no<>1) OR attr.atttypid<>field_type
               OR attr.atttypmod<>-1 OR attr.attidentity<>'' OR attr.attgenerated<>''
               OR attr.attnotnull<>(position_no=1) OR attr.atthasdef<>(position_no=1)
               OR (position_no=1 AND attr.initial IS DISTINCT FROM 'false') THEN
                RAISE EXCEPTION 'Existing field conflicts with manifest' USING ERRCODE='GC001';
            END IF;
        ELSIF recorded OR position_no=1 THEN
            RAISE EXCEPTION 'Recorded field missing' USING ERRCODE='GC001';
        ELSIF p_apply THEN
            EXECUTE format('ALTER TABLE goldcraft_inventory.%I ADD COLUMN %I pg_catalog.%I',
                           parts[1],parts[2],parts[3]);
        END IF;
    END LOOP;
    IF p_apply AND cardinality(history)<cardinality(p_fields) THEN
        UPDATE goldcraft_inventory.schema_version SET mp_fields=p_fields
            WHERE singleton AND version=1 AND ledger=p_ledger;
        IF NOT FOUND THEN RAISE EXCEPTION 'Missing ledger' USING ERRCODE='GC001'; END IF;
    END IF;
    RETURN actual;
END
$fields$;
REVOKE ALL ON FUNCTION goldcraft_inventory.scenario_fields(uuid,text[],boolean) FROM PUBLIC;
GRANT EXECUTE ON FUNCTION goldcraft_inventory.scenario_fields(uuid,text[],boolean) TO bingsang_coins_game;
COMMIT;
