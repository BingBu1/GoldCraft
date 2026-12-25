-- SPDX-License-Identifier: GPL-3.0-or-later
-- Use an isolated local ledger with 001..005 installed. No permanent writes.
\set ON_ERROR_STOP on
BEGIN;
SET LOCAL ROLE bingsang_coins_game;
DO $test$
DECLARE
    ledger_id uuid := goldcraft_inventory.scenario_ledger();
    other uuid := gen_random_uuid();
    base text[] := ARRAY['account.scenario_started.bool'];
    next_fields text[] := base || ARRAY['account.mp_test_score.int8','item.mp_test_time.timestamptz',
        'event.mp_test_tag.text','account.mp_test_flag.bool','item.mp_test_key.uuid','event.mp_test_count.int4'];
    bad text;
BEGIN
    IF ledger_id IS NULL OR goldcraft_inventory.scenario_fields(ledger_id,base,false) IS DISTINCT FROM ledger_id
        OR goldcraft_inventory.scenario_fields(other,next_fields,true) IS DISTINCT FROM ledger_id
        OR EXISTS(SELECT FROM pg_attribute WHERE attrelid='goldcraft_inventory.account'::regclass
                  AND attname='mp_test_score' AND NOT attisdropped) THEN
        RAISE EXCEPTION 'Wrong ledger or read-only preview changed the schema';
    END IF;
    PERFORM goldcraft_inventory.scenario_fields(ledger_id,base,true);
    BEGIN
        PERFORM goldcraft_inventory.scenario_fields(ledger_id,
            base || ARRAY['account.mp_test_score.int8','account.mp_test_score.int4'],false);
        RAISE EXCEPTION 'Conflicting fields passed read-only preview';
    EXCEPTION WHEN SQLSTATE 'GC001' THEN NULL;
    END;
    BEGIN
        PERFORM goldcraft_inventory.scenario_fields(ledger_id,
            base || ARRAY['account.mp_test_score.int8','account.mp_test_score.int4'],true);
        RAISE EXCEPTION 'Conflicting fields accepted';
    EXCEPTION WHEN SQLSTATE 'GC001' THEN NULL;
    END;
    IF EXISTS(SELECT FROM pg_attribute WHERE attrelid='goldcraft_inventory.account'::regclass
              AND attname='mp_test_score' AND NOT attisdropped) THEN
        RAISE EXCEPTION 'Failed batch left a column behind';
    END IF;
    FOREACH bad IN ARRAY ARRAY['account.coins.int8','asset.mp_bad.int8','account.mp_bad.float8',
            'account.mp_bad.int8 default 1','account.mp_bad..bool','account.mp_Test.bool',NULL] LOOP
        BEGIN
            PERFORM goldcraft_inventory.scenario_fields(ledger_id,array_append(base,bad),true);
            RAISE EXCEPTION 'Malformed field accepted';
        EXCEPTION WHEN SQLSTATE 'GC001' THEN NULL;
        END;
    END LOOP;
    PERFORM goldcraft_inventory.scenario_fields(ledger_id,next_fields,false);
    IF EXISTS(SELECT FROM pg_attribute WHERE attrelid='goldcraft_inventory.item'::regclass
              AND attname='mp_test_key' AND NOT attisdropped) THEN
        RAISE EXCEPTION 'Preview created a field';
    END IF;
    PERFORM goldcraft_inventory.scenario_fields(ledger_id,next_fields,true);
    PERFORM goldcraft_inventory.scenario_fields(ledger_id,next_fields,true);
    IF (SELECT count(*) FROM pg_attribute
        WHERE attrelid IN ('goldcraft_inventory.account'::regclass,'goldcraft_inventory.item'::regclass,
                           'goldcraft_inventory.event'::regclass)
          AND attname IN ('mp_test_score','mp_test_time','mp_test_tag','mp_test_flag','mp_test_key','mp_test_count')
          AND NOT attnotnull AND NOT atthasdef AND NOT attisdropped) <> 6 THEN
        RAISE EXCEPTION 'Expected six nullable fields';
    END IF;
    BEGIN
        PERFORM goldcraft_inventory.scenario_fields(ledger_id,base,true);
        RAISE EXCEPTION 'Downgrade accepted';
    EXCEPTION WHEN SQLSTATE 'GC001' THEN NULL;
    END;
    BEGIN
        PERFORM goldcraft_inventory.scenario_fields(ledger_id,
            base || ARRAY['account.mp_test_other.int8'] || next_fields[3:7],true);
        RAISE EXCEPTION 'Rewritten history accepted';
    EXCEPTION WHEN SQLSTATE 'GC001' THEN NULL;
    END;
    BEGIN
        ALTER TABLE goldcraft_inventory.account ADD COLUMN forbidden bigint;
        RAISE EXCEPTION 'Game role can run DDL';
    EXCEPTION WHEN insufficient_privilege THEN NULL;
    END;
    BEGIN
        UPDATE goldcraft_inventory.schema_version SET mp_fields=base;
        RAISE EXCEPTION 'Game role can reset history';
    EXCEPTION WHEN insufficient_privilege THEN NULL;
    END;
END
$test$;
ROLLBACK;
