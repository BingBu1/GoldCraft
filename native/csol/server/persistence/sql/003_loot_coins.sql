-- SPDX-License-Identifier: GPL-3.0-or-later
-- After 001_inventory.sql, as the dedicated NOLOGIN schema owner.
-- The game login has no direct table access or generic item operations.
BEGIN;
CREATE OR REPLACE FUNCTION goldcraft_inventory.coin_ledger()
RETURNS uuid LANGUAGE sql STABLE SECURITY DEFINER SET search_path=pg_catalog
AS $sql$ SELECT ledger FROM goldcraft_inventory.schema_version WHERE singleton AND version=1 $sql$;
CREATE OR REPLACE FUNCTION goldcraft_inventory.coin_apply(
    p_ledger uuid,p_event uuid,p_steam bigint,p_op smallint,
    p_asset text,p_amount bigint,p_reference uuid)
RETURNS TABLE(outcome text,coins bigint,item_count bigint,revision bigint,replayed boolean)
LANGUAGE plpgsql SECURITY DEFINER SET search_path=pg_catalog AS $sql$
BEGIN
    IF p_asset IS DISTINCT FROM '' OR p_reference IS NOT NULL OR p_op IS NULL OR
        p_amount IS NULL OR NOT ((p_op=0 AND p_amount=0) OR (p_op=1 AND p_amount BETWEEN 1 AND 1000)) THEN
        RETURN QUERY SELECT 'invalid',0::bigint,0::bigint,0::bigint,false;
        RETURN;
    END IF;
    RETURN QUERY SELECT a.* FROM goldcraft_inventory.apply(
        p_ledger,p_event,p_steam,p_op,p_asset,p_amount,p_reference) a;
END
$sql$;
REVOKE ALL ON FUNCTION goldcraft_inventory.coin_ledger() FROM PUBLIC;
REVOKE ALL ON FUNCTION goldcraft_inventory.coin_apply(uuid,uuid,bigint,smallint,text,bigint,uuid) FROM PUBLIC;
GRANT USAGE ON SCHEMA goldcraft_inventory TO bingsang_coins_game;
GRANT EXECUTE ON FUNCTION goldcraft_inventory.coin_ledger() TO bingsang_coins_game;
GRANT EXECUTE ON FUNCTION goldcraft_inventory.coin_apply(uuid,uuid,bigint,smallint,text,bigint,uuid) TO bingsang_coins_game;
COMMIT;
