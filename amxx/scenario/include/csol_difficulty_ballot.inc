// SPDX-License-Identifier: GPL-3.0-or-later
#if defined _csol_difficulty_ballot_included
    #endinput
#endif
#define _csol_difficulty_ballot_included

#define DIFFICULTY_BALLOT_PLUGIN "Scenario Difficulty Vote"
#define DIFFICULTY_BALLOT_MENU "CSOL Difficulty Ballot"
#define DIFFICULTY_BALLOT_COMMAND "csol_difficulty_vote"
#define DIFFICULTY_BALLOT_STATE "csol_difficulty_ballot_map"

// CSO_ZBS_DIFF_GRADE1..7 in the original Chinese localization.
new const g_DifficultyNames[][] = { "", "入门", "普通", "困难", "噩梦", "地狱", "炼狱", "炼狱Ⅰ" };
