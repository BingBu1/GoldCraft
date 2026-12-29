-- SPDX-License-Identifier: GPL-3.0-or-later
-- Operator migration. Run after the installed inventory scripts (001 through
-- 005 for a packaged local database). A generic 001-only database has no
-- scenario_apply wrapper. Run again after reinstalling either prior function.
-- Run as the schema owner on an offline, backed-up ledger. No role changes.
BEGIN;
SET LOCAL search_path=pg_catalog;

-- 001 generated these two CHECK names. Keep the item refund constraint and
-- its unique index intact in meaning, with a separate guard for coin refunds.
ALTER TABLE goldcraft_inventory.event
    DROP CONSTRAINT event_operation_check,
    DROP CONSTRAINT event_check,
    ADD CONSTRAINT event_operation_check CHECK(operation BETWEEN 1 AND 6),
    ADD CONSTRAINT event_check CHECK(
        (operation IN (4,6))=(reference IS NOT NULL)
        AND (operation NOT IN (5,6) OR asset=''));
CREATE UNIQUE INDEX IF NOT EXISTS one_coin_refund_per_debit
    ON goldcraft_inventory.event(reference) WHERE operation=6 AND outcome='applied';

CREATE OR REPLACE FUNCTION goldcraft_inventory.apply(
    p_ledger uuid,p_event uuid,p_steam bigint,p_operation smallint,
    p_asset text,p_amount bigint,p_reference uuid DEFAULT NULL)
RETURNS TABLE(outcome text,coins bigint,item_count bigint,revision bigint,replayed boolean)
LANGUAGE plpgsql SECURITY DEFINER SET search_path=pg_catalog AS $function$
DECLARE
    saved goldcraft_inventory.event%ROWTYPE;
    source goldcraft_inventory.event%ROWTYPE;
    current_coins bigint; current_item bigint:=0; current_revision bigint;
    started boolean;
    result text:='applied';
BEGIN
    IF p_ledger IS DISTINCT FROM (SELECT ledger FROM goldcraft_inventory.schema_version WHERE singleton AND version=1) THEN
        RETURN QUERY SELECT 'wrong_ledger',0::bigint,0::bigint,0::bigint,false; RETURN;
    END IF;
    IF p_event IS NULL OR p_event='00000000-0000-0000-0000-000000000000'::uuid OR p_steam IS NULL OR (p_steam >> 32)<>17825793 OR (p_steam & 4294967295)=0
        OR p_operation IS NULL OR p_operation NOT BETWEEN 0 AND 6 OR p_asset IS NULL OR p_amount IS NULL
        OR p_amount<0 OR p_amount>9000000000000000
        OR (p_operation=0 AND (p_amount<>0 OR p_reference IS NOT NULL))
        OR (p_operation<>0 AND p_amount=0)
        OR (p_operation=1 AND p_asset<>'' AND (p_amount>1150 OR p_asset NOT IN
            ('csol_item_258','csol_item_259','csol_item_260','csol_item_300')))
        OR (p_operation IN (2,3,4) AND p_asset !~ '^[a-z0-9_]{1,48}$')
        OR (p_operation IN (5,6) AND p_asset<>'')
        OR ((p_operation IN (4,6))<>(p_reference IS NOT NULL)) OR p_reference=p_event THEN
        RETURN QUERY SELECT 'invalid',0::bigint,0::bigint,0::bigint,false; RETURN;
    END IF;
    -- Lock an event before an account so retransmissions using a different
    -- account cannot apply twice. Hash collisions only serialize operations.
    PERFORM pg_advisory_xact_lock(hashtextextended(p_event::text,0));
    SELECT * INTO saved FROM goldcraft_inventory.event WHERE id=p_event;
    IF FOUND THEN
        IF saved.steam_id=p_steam AND saved.operation=p_operation AND saved.asset=p_asset AND
            saved.amount=p_amount AND saved.reference IS NOT DISTINCT FROM p_reference THEN
            RETURN QUERY SELECT saved.outcome,saved.coins_after,saved.item_after,saved.revision_after,true;
        ELSE
            RETURN QUERY SELECT 'conflict',0::bigint,0::bigint,0::bigint,true;
        END IF; RETURN;
    END IF;
    INSERT INTO goldcraft_inventory.account(steam_id) VALUES(p_steam) ON CONFLICT DO NOTHING;
    SELECT a.coins,a.revision,a.scenario_started INTO current_coins,current_revision,started
        FROM goldcraft_inventory.account a WHERE steam_id=p_steam FOR UPDATE;
    -- Serialize the one-time bundle with every mutation. Do not turn a
    -- zero balance into a new grant, even on a pre-existing item account.
    -- The generic inventory also runs without the optional scenario catalog.
    IF NOT started AND (SELECT count(*) FROM goldcraft_inventory.asset
            WHERE (name,original_item_id) IN (('csol_item_258',258),('csol_item_259',259),
                ('csol_item_260',260),('csol_item_300',300)))=4 THEN
        INSERT INTO goldcraft_inventory.item(steam_id,asset,quantity)
            SELECT p_steam,name,10 FROM goldcraft_inventory.asset
            WHERE original_item_id IN (258,259,260,300)
            ON CONFLICT DO NOTHING;
        UPDATE goldcraft_inventory.account SET scenario_started=true WHERE steam_id=p_steam;
    END IF;
    IF p_asset<>'' THEN
        IF NOT EXISTS(SELECT 1 FROM goldcraft_inventory.asset WHERE name=p_asset) THEN
            RETURN QUERY SELECT 'invalid',current_coins,0::bigint,current_revision,false; RETURN;
        END IF;
        INSERT INTO goldcraft_inventory.item(steam_id,asset) VALUES(p_steam,p_asset) ON CONFLICT DO NOTHING;
        SELECT quantity INTO current_item FROM goldcraft_inventory.item WHERE steam_id=p_steam AND asset=p_asset;
    END IF;
    IF p_operation=0 THEN
        RETURN QUERY SELECT 'applied',current_coins,current_item,current_revision,false; RETURN;
    ELSIF p_operation=1 THEN
        -- The optional bonus is part of the same box and idempotency key.
        IF p_amount>9000000000000000-current_coins OR
            (p_asset<>'' AND current_item>=9000000000000000) THEN result:='invalid';
        ELSE
            current_coins:=current_coins+p_amount;
            IF p_asset<>'' THEN current_item:=current_item+1; END IF;
        END IF;
    ELSIF p_operation=2 THEN
        IF p_amount>9000000000000000-current_item THEN result:='invalid';
        ELSE current_item:=current_item+p_amount; END IF;
    ELSIF p_operation=3 THEN
        IF current_item<p_amount THEN result:='insufficient';
        ELSE current_item:=current_item-p_amount; END IF;
    ELSIF p_operation=5 THEN
        IF current_coins<p_amount THEN result:='insufficient';
        ELSE current_coins:=current_coins-p_amount; END IF;
    ELSIF p_operation=6 THEN
        SELECT * INTO source FROM goldcraft_inventory.event WHERE id=p_reference;
        IF NOT FOUND OR source.operation<>5 OR source.outcome<>'applied' OR source.steam_id<>p_steam
            OR source.asset<>'' OR source.amount<>p_amount
            OR EXISTS(SELECT 1 FROM goldcraft_inventory.event e
                WHERE e.reference=p_reference AND e.operation=6 AND e.outcome='applied')
            OR p_amount>9000000000000000-current_coins THEN result:='invalid';
        ELSE current_coins:=current_coins+p_amount; END IF;
    ELSE
        SELECT * INTO source FROM goldcraft_inventory.event WHERE id=p_reference;
        IF NOT FOUND OR source.operation<>3 OR source.outcome<>'applied' OR source.steam_id<>p_steam
            OR source.asset<>p_asset OR source.amount<>p_amount
            OR EXISTS(SELECT 1 FROM goldcraft_inventory.event e WHERE e.reference=p_reference AND e.operation=4 AND e.outcome='applied')
            OR p_amount>9000000000000000-current_item THEN result:='invalid';
        ELSE current_item:=current_item+p_amount; END IF;
    END IF;
    IF result='applied' THEN
        current_revision:=current_revision+1;
        UPDATE goldcraft_inventory.account a SET coins=current_coins,revision=current_revision WHERE steam_id=p_steam;
        IF p_asset<>'' THEN UPDATE goldcraft_inventory.item SET quantity=current_item WHERE steam_id=p_steam AND asset=p_asset; END IF;
    END IF;
    INSERT INTO goldcraft_inventory.event(id,steam_id,operation,asset,amount,reference,outcome,coins_after,item_after,revision_after)
        VALUES(p_event,p_steam,p_operation,p_asset,p_amount,p_reference,result,current_coins,current_item,current_revision);
    RETURN QUERY SELECT result,current_coins,current_item,current_revision,false;
END
$function$;
REVOKE ALL ON FUNCTION goldcraft_inventory.apply(uuid,uuid,bigint,smallint,text,bigint,uuid) FROM PUBLIC;

-- CREATE OR REPLACE retains the owner and explicit grants. Do not introduce
-- the packaged game role or a new public entry point in a generic database.
DO $migration$
BEGIN
    IF to_regprocedure('goldcraft_inventory.scenario_apply(uuid,uuid,bigint,smallint,text,bigint,uuid)') IS NOT NULL THEN
        EXECUTE $wrapper$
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
         OR (p_op=1 AND p_amount BETWEEN 1 AND 1150 AND p_reference IS NULL)
         OR (p_op=3 AND p_asset<>'' AND p_amount=1 AND p_reference IS NULL)
         OR (p_op=4 AND p_asset<>'' AND p_amount=1 AND p_reference IS NOT NULL)
         OR (p_op=5 AND p_asset='' AND p_amount>=1 AND p_reference IS NULL)
         OR (p_op=6 AND p_asset='' AND p_amount>=1 AND p_reference IS NOT NULL)) THEN
        RETURN QUERY SELECT 'invalid',0::bigint,0::bigint,0::bigint,false;
        RETURN;
    END IF;
    RETURN QUERY SELECT a.* FROM goldcraft_inventory.apply(
        p_ledger,p_event,p_steam,p_op,p_asset,p_amount,p_reference) a;
END
$sql$;
$wrapper$;
        REVOKE ALL ON FUNCTION goldcraft_inventory.scenario_apply(uuid,uuid,bigint,smallint,text,bigint,uuid) FROM PUBLIC;
    END IF;
END
$migration$;
COMMIT;
