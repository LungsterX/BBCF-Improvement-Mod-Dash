# Combo hunt (first version, untested in game)

Finds the timing of each step of a combo in training mode.

1. Training mode: set characters, positions and counter hit. P1 on the left, facing right.
2. Open the TAS combo editor, open "Combo hunt", press "Start hunt".

Type the route in the panel's "Route" box, moves separated by `>`. It starts filled with Jin's route
against Litchi:

`6B > j.214C > dash 2B > 5C > sj9 > j.C > j.2C > j9 > j.2C > j.C > j.D > dash 22C > 6B > j.214C > dash 3C > 214B > ~C`

- `dash X`, `bdash X`: an attack with a forward dash or backdash.
- `sj7`-`sj9`: super jump. `j7`-`j9` or `jc` (= `j9`): jump.
- `j.` is dropped from the input. `22X` is pressed as 2, 5, 2X. `~C` is a follow-up button.

The box is saved to `BBCF_IM\ComboHunt\combo.txt`. `route.txt` is no longer read.

A dash attack is one input: the attack with the dash flag forced on its own frame (the down-direction
rules of the Dash Button do not apply to the hunt). The same frame is tried first, for every wait. If
none works, the dash is pressed 1 frame before the attack, then 2, up to 8, holding 6 in between.
`dash_lead` in the results is that number; `34+dash3` means wait 34, dash 3 frames before the attack.
While a hunt runs, P1 has the Dash Button with or without the "Add Dash Button" setting. `sp` can be
typed in TAS commands, like `ap`.

"Then try every timing": after a route is found, each step is delayed by 0 to 10 frames (and, for a
dash attack, the dash moved up to 8 frames ahead), with the earlier steps as in the route. Each timing
that works is followed until the combo is finished or cannot be. Results: `variations_<time>.csv`.
A timing that takes more than 400 tries to settle is marked "not settled". It is a long run.

`sheet_<time>.xlsx` shows frame by frame the route found and one column for each kind of dead end,
colored: startup green, active red, hitstop gray, recovery blue, landing magenta, movement light blue.
It is written when the hunt ends or is stopped. Tries taken from saved results give no columns. The
phases come from the move's script; a move that jumps inside its script may be labelled wrongly.

Results: `BBCF_IM\ComboHunt\results_<time>.csv`, one row per try.

- `gap`: frames waited between the previous step's last input and this step's input.
- `press_frame`: frame of the step's last input, counted from the saved start position; the first frame is 1, as for `hit_frame`.
- `earlier_gaps`: the gaps used for the steps before.

With "Stop at first full route" ticked, each step is followed as soon as it works, earliest wait
first. If the later steps find nothing, it goes on from that step's next wait. This includes movement
steps, so later dashes are tried too. Unticked, every wait of each step is tried and every working
one is followed; full routes are listed in `routes_<time>.csv`.

Also with the box ticked, a step after a hit is first pressed on the frame that hit lands. Earlier
presses are not tried.

A step's waits end early once the opponent leaves hitstun before the press ("combo dropped"): a later
press cannot continue the combo. A frozen opponent (`CmnActFreeze`) counts as in hitstun.

They also end when even the move's first possible active frame, read from the game's own scripts,
comes after the opponent leaves hitstun ("too late"). Whether it became active does not matter, so a
proximity move that stayed out of range while there was still time keeps being tried. This cut is not
made while an earlier move could still hit (and so extend the hitstun), or when the move has no
active frames in its own script (projectiles).

With the box ticked, a movement step (dash) is first probed by repeating its input, to find the
earliest frame it can happen; testing starts just before that.

"Skip equivalent observed states (approximate)": off by default, so every distinct timing stays
available for later steps to test. When enabled, waits are treated as duplicates only if they hit on
the same frame with the same dash lead and the same recorded positions, facing, actions, sprites,
frame counters, action times, hitstop, hitstun and hit counts for both players. Unread game state can
still differ, so leave it off when completeness matters.

With the box ticked, "the frame that hit lands" means the attack's press, so an earlier dash can be
pressed during the hit stop.

"Record frames" writes `trace_<time>.csv` beside the results: for every played frame, both
characters' position, facing, action, sprite, frame of the sprite, action time, hit stop, hitstun and
hit count. A `#run` line before the frames gives the input played after frame `from`, in TAS command
notation. It is off by default; a long hunt makes a large file. Tries taken from saved results are not
played, so they have no frames: untick "Reuse saved results" to record them.

"Turbo" runs extra game ticks while a try plays. "Turbo during watch phases" is on by default and
fast-forwards the observation-only hitstop/recovery watch too; turn it off to watch those frames at
normal speed. Check that a turbo run gives the same rows as a normal one before trusting it.

Tries start from a savestate taken after the chosen steps, and end as soon as they succeed.

"Reuse saved results": tries already made with the same characters, positions, dummy stance, turbo
and watch-phase settings, earlier moves and build are not played again. Counter hit is not detected:
clear the saved results after changing it.

## Which frames are tried

With "Stop at first full route", an attack that follows an attack is not tried on every frame. The hunt
first plays on without pressing anything (one attempt, "watch" in the results) to see where the hit's
hitstop ends and where P1 can act again. It tries the last hitstop frame, which is the earliest cancel;
if nothing comes out, it goes to the first free frame (5 frames earlier for the rhythm chart, for buffered
presses) and only tries the frames in between if the rest fails. Presses during the hitstop are not tried
one by one: the chart counts them as the cancel. The cancel list is not read; the try itself shows
whether the move cancels. Jumps, dashes on their own and "every route" searches work as before.

## Rhythm chart

When the search ends with a route, `chart.txt` is written: for each move, every situation the previous
move can leave (named by the frame it connects on) and every press frame that works from it. At most
24 situations per move are mapped, plus the route's own. Two tries that connect on the same frame are
assumed to leave the same situation. Dash steps are mapped with the route's dash timing only.

"Rhythm practice" (in the Combo hunt panel; it leaves TAS mode) plays the chart. Jumps and dashes use
the "Move" lane. A motion is one note, timed on its button. The number is how many frames early (-) or
late (+) the press was; the color is what the game then did, and later notes move with you. The watcher
keeps the route alive while the opponent is in hitstun or `CmnActFreeze`, even if the hitstun counter
reaches zero during Freeze. It waits for the game to leave that state rather than estimating Freeze's
remaining frames from the hitstun counter; an attack already started can still connect as the opponent
recovers.

| Color | Meaning |
|---|---|
| Green | connects on the same frame as the route |
| Dark green | connects on another frame, no later window gets smaller |
| Yellow | a later window gets smaller |
| Red | another move came out, the move missed, or the combo cannot be finished |

To revisit if it causes trouble: a crouching normal can be input on the same frame as a dash, but if the
dash cannot be buffered at that point, `Dash + 3C` may be impossible by hand, while `Dash`, then `3C`
one frame later works.

## All routes

`all_routes_<time>.xlsx` has one row per complete route (up to 20,000): for each move its wait, dash
timing, press frame, hit frame and slack. Slack is how many timings of that move connect after the same
earlier ones; "Tightest slack" is the smallest in the route, so sort it largest first for the most
forgiving routes. To get every route, untick "Stop at first full route"; otherwise there is one row and
slack reads "not swept". With "Skip equivalent observed states" enabled, only one of a set of
identical observed outcomes is followed.

To see routes frame by frame, type their numbers in "Route numbers to draw" (up to 50), start from the
same position as the hunt and press "Draw these routes": each becomes a column of `drawn_<time>.xlsx`.
The list is kept until the next hunt or game restart, and only for a hunt run in this game.

`grouped_routes_<time>.xlsx` has one row per different result (the frames every move connects on), with
the range of waits and dash timings seen and the number of ways to get it, most ways first. Not every mix
of values inside the ranges necessarily works. It counts only the routes listed in `all_routes`.

When a hunt ends or is stopped, the status line gives the total attempts made.

## Second copy test (stage 1 of parallel copies, untested in game)

In training, at the start position, open "Combo hunt":

1. "Run check in a second copy": a visible copy of the game starts, goes to training with the same
   characters, stage and counter hit setting, is placed at the same positions, and runs 5B > 5C > 3C.
2. "Run check in this game": the same route and settings here.

The panel says whether the two `check_chart.txt` files are identical. The copy's files are in
`BBCF_IM\ComboHunt\copy\`, its log is `BBCF_IM\DEBUG_worker16.txt`.

Only positions, characters, stage, counter hit and the dummy's crouch are carried over. Health,
Heat and character-specific state (Litchi's staff) are training defaults.

"Hunt in a second copy" makes "Start hunt" run your route, with your settings, in one visible
copy. Its results, routes and chart are in `BBCF_IM\ComboHunt\copy\`. "Close second copy" (shown
while it runs) ends it; rows already written stay. It also ends when this game closes.

Not done yet: hidden copies, and sharing a hunt's work between them.
