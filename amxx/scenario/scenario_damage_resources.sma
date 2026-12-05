// SPDX-License-Identifier: GPL-3.0-or-later
#include <amxmodx>

new const catalog[] = "models/csol/damage_skins.json";
new const font[] = "resource/font/df_gb_y9.ttf";
new const downloadList[] = "resource/FloatingDamage/downloads.lst";

public plugin_init()
{
    register_plugin("CSOL damage skin downloads", "1.0", "BingSang");
}

public plugin_precache()
{
    new file = fopen(downloadList, "rt");
    if (!file)
    {
        log_amx("Missing damage resource list: %s", downloadList);
        return;
    }
    if (file_exists(catalog, true)) precache_generic(catalog);
    if (file_exists(font, true)) precache_generic(font);

    new name[64], path[64];
    while (fgets(file, name, charsmax(name)))
    {
        trim(name);
        new length = strlen(name);
        if (length <= 4 || length + strlen("resource/FloatingDamage/") >= sizeof path ||
            !equal(name[length - 4], ".tga"))
            continue;
        new i;
        for (i = 0; i < length - 4; i++)
        {
            if (!isalnum(name[i]) && name[i] != '_') break;
        }
        if (i != length - 4) continue;
        formatex(path, charsmax(path), "resource/FloatingDamage/%s", name);
        if (file_exists(path, true)) precache_generic(path);
        else log_amx("Missing damage image: %s", path);
    }
    fclose(file);
}
