-- SPDX-License-Identifier: GPL-3.0-or-later
-- Install with 001, 002 and 003 as the dedicated NOLOGIN owner. Preserve
-- the R13d coin-only entry point so a binary rollback remains possible.
BEGIN;
CREATE OR REPLACE FUNCTION goldcraft_inventory.scenario_ledger()
RETURNS uuid LANGUAGE sql STABLE SECURITY DEFINER SET search_path=pg_catalog
AS $sql$
    SELECT ledger FROM goldcraft_inventory.schema_version WHERE singleton AND version=1
      AND (SELECT count(*) FROM goldcraft_inventory.asset
           WHERE (name,original_item_id) IN (('csol_item_258',258),('csol_item_259',259),
               ('csol_item_260',260),('csol_item_300',300)))=4
$sql$;

CREATE OR REPLACE FUNCTION goldcraft_inventory.scenario_apply(
    p_ledger uuid,p_event uuid,p_steam bigint,p_op smallint,
    p_asset text,p_amount bigint,p_reference uuid)
RETURNS TABLE(outcome text,coins bigint,item_count bigint,revision bigint,replayed boolean)
LANGUAGE plpgsql SECURITY DEFINER SET search_path=pg_catalog AS $sql$
BEGIN
    -- No arbitrary item grants, item IDs, exchange rates or direct table writes.
    IF p_asset IS NULL OR p_asset NOT IN ('','csol_item_258','csol_item_259','csol_item_260','csol_item_300')
        OR p_op IS NULL OR p_amount IS NULL OR NOT (
            (p_op=0 AND p_amount=0 AND p_reference IS NULL)
         OR (p_op=1 AND p_amount BETWEEN 1 AND 1000 AND p_reference IS NULL)
         OR (p_op=3 AND p_asset<>'' AND p_amount=1 AND p_reference IS NULL)
         OR (p_op=4 AND p_asset<>'' AND p_amount=1 AND p_reference IS NOT NULL)) THEN
        RETURN QUERY SELECT 'invalid',0::bigint,0::bigint,0::bigint,false;
        RETURN;
    END IF;
    RETURN QUERY SELECT a.* FROM goldcraft_inventory.apply(
        p_ledger,p_event,p_steam,p_op,p_asset,p_amount,p_reference) a;
END
$sql$;
REVOKE ALL ON FUNCTION goldcraft_inventory.scenario_ledger() FROM PUBLIC;
REVOKE ALL ON FUNCTION goldcraft_inventory.scenario_apply(uuid,uuid,bigint,smallint,text,bigint,uuid) FROM PUBLIC;
GRANT EXECUTE ON FUNCTION goldcraft_inventory.scenario_ledger() TO bingsang_coins_game;
GRANT EXECUTE ON FUNCTION goldcraft_inventory.scenario_apply(uuid,uuid,bigint,smallint,text,bigint,uuid) TO bingsang_coins_game;
COMMIT;
