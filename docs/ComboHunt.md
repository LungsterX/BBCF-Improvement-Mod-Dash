# Combo hunt (first version, untested in game)

Finds the timing of each step of a combo in training mode.

1. Training mode: set characters, positions and counter hit. P1 on the left, facing right.
2. Open the TAS combo editor, open "Combo hunt", press "Start hunt".

The default route is Jin's `6B > 214C, dash, 3C`. Edit `BBCF_IM\ComboHunt\route.txt` to change it.

Results: `BBCF_IM\ComboHunt\results_<time>.csv`, one row per try.

- `gap`: frames waited between the previous step's last input and this step's input.
- `press_frame`: frame of the step's last input, counted from the saved start position; the first frame is 1, as for `hit_frame`.
- `earlier_gaps`: the gaps used for the steps before.

With "Stop at first full route" ticked, the search moves on at the first gap that works. Unticked,
for each step every gap is tried. The search then follows the first working gap, and goes back to
the next one if a later step has none. With "Stop at first full route" unticked it follows every
working gap, up to the max wait. Full routes are listed in `routes_<time>.csv`.

In that mode a movement step (dash) is first probed by repeating its input, to find the earliest frame
it can happen, and the step before it is followed from its latest working gap.

"Skip duplicate timings": waits of a step that hit on the same frame are treated as one situation,
so later steps are searched once for them. This is an assumption; untick it to search each.

"Turbo" runs extra game ticks while a try plays. Check that a turbo run gives the same rows as a
normal one before trusting it.

Tries start from a savestate taken after the chosen steps, and end as soon as they succeed.

"Reuse saved results": tries already made with the same characters, positions, dummy stance, turbo
setting, earlier moves and build are not played again. Counter hit is not detected: clear the saved
results after changing it.

When the search ends with a route, every wait of each of its moves is tried once more and written to
`chart.txt`. "Rhythm practice" (in the Combo hunt panel; it leaves TAS mode) plays that chart. Each window
is only known to make that move work; it does not promise the rest of the route.

## Second copy test (stage 1 of parallel copies, untested in game)

In training, at the start position, open "Combo hunt":

1. "Run check in a second copy": a visible copy of the game starts, goes to training with the same
   characters, stage and counter hit setting, is placed at the same positions, and runs 5B > 5C > 3C.
2. "Run check in this game": the same route and settings here.

The panel says whether the two `check_chart.txt` files are identical. The copy's files are in
`BBCF_IM\ComboHunt\copy\`, its log is `BBCF_IM\DEBUG_worker16.txt`.

Only positions, characters, stage, counter hit and the dummy's crouch are carried over. Health,
Heat and character-specific state (Litchi's staff) are training defaults.

Not done yet: hidden copies, and sharing a hunt's work between them.
