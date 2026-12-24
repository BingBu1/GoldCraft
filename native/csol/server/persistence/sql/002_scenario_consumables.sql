-- SPDX-License-Identifier: GPL-3.0-or-later
-- Apply after 001_inventory.sql in the intended database as its owner.
-- MP/client identities: 258 = 30% recovery, 259 = full recovery,
-- 260 = personal revival, 300 = failed-round retry. No balances are granted.
BEGIN;
INSERT INTO goldcraft_inventory.asset(name, original_item_id) VALUES
    ('csol_item_258', 258), ('csol_item_259', 259),
    ('csol_item_260', 260), ('csol_item_300', 300)
ON CONFLICT DO NOTHING;

-- Do not overwrite an operator's conflicting mapping or accept it silently.
DO $check$
BEGIN
    IF EXISTS (
        SELECT 1 FROM (VALUES
            ('csol_item_258', 258), ('csol_item_259', 259),
            ('csol_item_260', 260), ('csol_item_300', 300)
        ) AS required(name, item_id)
        LEFT JOIN goldcraft_inventory.asset AS actual
            ON actual.name = required.name AND actual.original_item_id = required.item_id
        WHERE actual.name IS NULL
    ) THEN
        RAISE EXCEPTION 'Scenario consumable asset mapping conflicts with existing data';
    END IF;
END
$check$;
COMMIT;
