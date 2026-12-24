-- SPDX-License-Identifier: GPL-3.0-or-later
-- Explicit isolated PostgreSQL 18 test database only. No connection is made
-- by writing this script. Apply migration 001 first as its owner.
\set ON_ERROR_STOP on
BEGIN;
DO $test$
DECLARE
    ledger uuid; one uuid:=gen_random_uuid(); debit uuid:=gen_random_uuid();
    owner bigint:=76561197960265729; other bigint:=76561197960265730;
    result record; saved_revision bigint;
BEGIN
    IF current_database()<>'goldcraft_persistence_test' THEN RAISE EXCEPTION 'isolated test database required'; END IF;
    IF current_setting('server_version_num')::integer<180000 THEN RAISE EXCEPTION 'PostgreSQL 18 required'; END IF;
    SELECT s.ledger INTO ledger FROM goldcraft_inventory.schema_version s WHERE singleton;
    IF EXISTS(SELECT 1 FROM goldcraft_inventory.account WHERE steam_id IN(owner,other)) THEN
        RAISE EXCEPTION 'test identities must be absent';
    END IF;
    INSERT INTO goldcraft_inventory.asset(name,original_item_id) VALUES('fixture_item',2147483647);
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,one,owner,2::smallint,'fixture_item',2);
    IF result.outcome<>'applied' OR result.item_count<>2 OR result.replayed THEN RAISE EXCEPTION 'credit'; END IF;
    saved_revision:=result.revision;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,one,owner,2::smallint,'fixture_item',2);
    IF result.item_count<>2 OR NOT result.replayed OR result.revision<>saved_revision THEN RAISE EXCEPTION 'credit replay'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,one,other,2::smallint,'fixture_item',2);
    IF result.outcome<>'conflict' THEN RAISE EXCEPTION 'cross-account event collision'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,one,owner,2::smallint,'fixture_item',3);
    IF result.outcome<>'conflict' THEN RAISE EXCEPTION 'amount collision'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,debit,owner,3::smallint,'fixture_item',2);
    IF result.outcome<>'applied' OR result.item_count<>0 THEN RAISE EXCEPTION 'atomic debit'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,debit,owner,3::smallint,'fixture_item',2);
    IF result.item_count<>0 OR NOT result.replayed THEN RAISE EXCEPTION 'debit replay'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,gen_random_uuid(),owner,3::smallint,'fixture_item',1);
    IF result.outcome<>'insufficient' OR result.item_count<>0 THEN RAISE EXCEPTION 'insufficient'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,gen_random_uuid(),owner,4::smallint,'fixture_item',2,debit);
    IF result.outcome<>'applied' OR result.item_count<>2 THEN RAISE EXCEPTION 'compensation'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,gen_random_uuid(),owner,4::smallint,'fixture_item',2,debit);
    IF result.outcome<>'invalid' OR result.item_count<>2 THEN RAISE EXCEPTION 'double compensation'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,gen_random_uuid(),owner,1::smallint,'',7);
    IF result.outcome<>'applied' OR result.coins<>7 THEN RAISE EXCEPTION 'coin credit'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,gen_random_uuid(),owner,1::smallint,'',-1);
    IF result.outcome<>'invalid' THEN RAISE EXCEPTION 'no coin spending'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,gen_random_uuid(),owner,1::smallint,'',9000000000000000);
    IF result.outcome<>'invalid' OR result.coins<>7 THEN RAISE EXCEPTION 'overflow'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(gen_random_uuid(),gen_random_uuid(),owner,0::smallint,'',0);
    IF result.outcome<>'wrong_ledger' THEN RAISE EXCEPTION 'wrong database'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,gen_random_uuid(),1,0::smallint,'',0);
    IF result.outcome<>'invalid' THEN RAISE EXCEPTION 'untrusted account format'; END IF;
    SELECT * INTO result FROM goldcraft_inventory.apply(ledger,gen_random_uuid(),owner,0::smallint,'fixture_item',0);
    IF result.outcome<>'applied' OR result.coins<>7 OR result.item_count<>2 THEN RAISE EXCEPTION 'stable snapshot'; END IF;
END
$test$;
ROLLBACK;
\echo 'PostgreSQL transaction and idempotency assertions passed; fixture rolled back.'
