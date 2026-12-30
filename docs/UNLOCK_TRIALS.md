# Offline time trials and speedruns

Choose **Options → UNBOUND → Speedrun → Open all races** or set `UnlockTrials=1` under `[Startup]` in `unbound.ini` and restart to choose any time trial or speedrun offline. The default is 0. Turn this off, set [Race connection](OFFLINE_TRIALS.md) to **Ask as before** and restart to use the usual login prompts and unlocks. If both switches are on, the game sets the local user once before opening the offline list.

While disconnected the two race buttons go directly to the game's Play Offline screens. The mod answers unlock questions only when building those menus or selecting a trial. It never sets a profile value. Finishing a race still uses the game's normal results, achievements and saving rules.

## Lab checks

At 2560×1440, Playground Three was locked in the isolated profile. Its normal unlock criteria and grey label were still shown, but Start Race worked. The game loaded all six parts, started the trial and restarted it. The profile SHA-256 was identical before launch, at course selection, in the race, after restart and after normal exit.

The offline speedrun list opened and the Prologue started and restarted. Testing did not cover every map, finishing a race or connecting to a leaderboard.
