# Go straight to offline races

Set **Options → UNBOUND → Interface → Race connection** to **Offline at once**
(`[Startup] OfflineTrials=1`) and restart to skip the online question when
opening Time Trial or Speed Run. The default is 0. Leave it off for
replacement servers such as MedgeNet. This setting gives no additional
unlocks and leaves online-only requests alone.

[Open all races](UNLOCK_TRIALS.md) also opens these menus offline. With both
options on, the game chooses the local user once before opening the unlocked
list. Both require the same confirmed offline state. Turn both off to restore
the original connection question.

The two main menu actions install their own offline delegates. During
these actions only, Unbound suppresses StartConnection(false) for the matching
login handler. SetLocalUserNum runs first, then the original PlayOfflineCallback
runs once. The same callback handles a manual offline choice. It selects
TdTTSelectStretchOffline or TdLRSelectLevelOffline and clears the delegate.
A missing completion hook leaves the original question in place.

## What happens to results

Time trials still use the level clock. For chapter races see [Exact chapter clock](dev/EXACT_CLOCK.md). For an offline personal
best, TdSPTimeTrialPostProcessing requests a local ghost if the new rating is
positive. TdOfflineGhostStorageManager uses save type 0 and the stretch ID.
TdSPPostProcessingBase updates the profile's stretch data and total rating
and asks the game to write the profile. Unbound has no hook on those paths.

The offline test checks both menu actions, the selected user at callback time,
a missing hook, a missing delegate, a required connection and an unrelated
request. This establishes dispatch order. Confirming persisted results requires
finishing the same qualifying race through both menu paths, restarting and
checking times, stars and ghost playback.

At 2560×1440 in both engine modes, the lab profile reached the same offline course
list with the switch on and after choosing Play Offline manually. The new
path logged local user 0. With Open all races off, all courses were locked and the Speed Run entry
was hidden on this profile. With both switches on, the Speed Run and Time Trial
lists each opened offline with one callback for local user 0. Locked labels
could still appear. No finished race or saved ghost was verified.
