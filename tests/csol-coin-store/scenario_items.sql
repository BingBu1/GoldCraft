-- SPDX-License-Identifier: GPL-3.0-or-later
-- Run after migrations 001..004, as owner, only in the isolated test DB.
\set ON_ERROR_STOP on
BEGIN;
DO $check$
DECLARE
    ledger uuid := goldcraft_inventory.scenario_ledger();
    old_player bigint := 76561197960265731;
    new_player bigint := 76561197960265732;
    event_key uuid := gen_random_uuid();
    debit_key uuid := gen_random_uuid();
    row_data record;
    amounts bigint[];
BEGIN
    IF current_database() <> 'goldcraft_persistence_test' OR ledger IS NULL OR
        current_setting('server_version_num')::integer < 180000 THEN
        RAISE EXCEPTION 'an isolated PostgreSQL 18 test ledger is required';
    END IF;
    IF EXISTS(SELECT 1 FROM goldcraft_inventory.account WHERE steam_id IN (new_player,old_player)) THEN
        RAISE EXCEPTION 'test accounts must be absent';
    END IF;
    INSERT INTO goldcraft_inventory.account(steam_id,coins) VALUES(old_player,345);
    INSERT INTO goldcraft_inventory.item(steam_id,asset,quantity) VALUES
        (old_player,'csol_item_258',0),(old_player,'csol_item_260',23);
    SELECT * INTO row_data FROM goldcraft_inventory.scenario_apply(
        ledger,gen_random_uuid(),old_player,0::smallint,'csol_item_258',0,NULL);
    IF row_data.outcome <> 'applied' OR row_data.coins <> 345 OR row_data.item_count <> 0 THEN
        RAISE EXCEPTION 'existing zero or coins reset';
    END IF;
    SELECT array_agg(quantity ORDER BY asset) INTO amounts FROM goldcraft_inventory.item WHERE steam_id=old_player;
    IF amounts IS DISTINCT FROM ARRAY[0,10,23,10]::bigint[] THEN RAISE EXCEPTION 'partial upgrade'; END IF;
    SELECT * INTO row_data FROM goldcraft_inventory.scenario_apply(
        ledger,event_key,new_player,1::smallint,'csol_item_300',200,NULL);
    IF row_data.outcome <> 'applied' OR row_data.coins <> 200 OR row_data.item_count <> 11 OR
        row_data.revision <> 1 OR row_data.replayed THEN RAISE EXCEPTION 'first contact is a pickup'; END IF;
    SELECT * INTO row_data FROM goldcraft_inventory.scenario_apply(
        ledger,event_key,new_player,1::smallint,'csol_item_300',200,NULL);
    IF NOT row_data.replayed OR row_data.item_count <> 11 OR row_data.coins <> 200 THEN
        RAISE EXCEPTION 'same box twice';
    END IF;
    SELECT * INTO row_data FROM goldcraft_inventory.scenario_apply(
        ledger,event_key,new_player,1::smallint,'csol_item_259',200,NULL);
    IF row_data.outcome <> 'conflict' THEN RAISE EXCEPTION 'rerolled box'; END IF;
    SELECT * INTO row_data FROM goldcraft_inventory.scenario_apply(
        ledger,debit_key,new_player,3::smallint,'csol_item_300',1,NULL);
    IF row_data.outcome <> 'applied' OR row_data.item_count <> 10 THEN RAISE EXCEPTION 'consume retry'; END IF;
    SELECT * INTO row_data FROM goldcraft_inventory.scenario_apply(
        ledger,gen_random_uuid(),new_player,4::smallint,'csol_item_300',1,debit_key);
    IF row_data.outcome <> 'applied' OR row_data.item_count <> 11 THEN RAISE EXCEPTION 'unused retry'; END IF;
    SELECT * INTO row_data FROM goldcraft_inventory.scenario_apply(
        ledger,gen_random_uuid(),new_player,4::smallint,'csol_item_300',1,debit_key);
    IF row_data.outcome <> 'invalid' THEN RAISE EXCEPTION 'second refund'; END IF;
    SELECT * INTO row_data FROM goldcraft_inventory.coin_apply(
        ledger,gen_random_uuid(),new_player,1::smallint,'',100,NULL);
    IF row_data.outcome <> 'applied' OR row_data.coins <> 300 THEN RAISE EXCEPTION 'rollback coin ABI'; END IF;
    SELECT array_agg(quantity ORDER BY asset) INTO amounts FROM goldcraft_inventory.item WHERE steam_id=new_player;
    IF amounts IS DISTINCT FROM ARRAY[10,10,10,11]::bigint[] THEN RAISE EXCEPTION 'unexpected final balances'; END IF;
END
$check$;
ROLLBACK;
