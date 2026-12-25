# Combo hunt (first version, untested in game)

Finds the timing of each step of a combo in training mode.

1. Training mode: set characters, positions and counter hit. P1 on the left, facing right.
2. Open the TAS combo editor, open "Combo hunt", press "Start hunt".

The default route is Jin's `6B > 214C, dash, 3C`. Edit `BBCF_IM\ComboHunt\route.txt` to change it.

Results: `BBCF_IM\ComboHunt\results_<time>.csv`, one row per try.

- `gap`: frames waited between the previous step's last input and this step's input.
- `press_frame`: frame of the step's last input, counted from the saved start position.
- `earlier_gaps`: the gaps used for the steps before.

With "Stop at first full route" ticked, the search moves on at the first gap that works. Unticked,
for each step every gap is tried. The search then follows the first working gap, and goes back to
the next one if a later step has none. With "Stop at first full route" unticked it follows every
working gap, up to the max wait. Full routes are listed in `routes_<time>.csv`.

In that mode a movement step (dash) is first probed by repeating its input, to find the earliest frame
it can happen, and the step before it is followed from its latest working gap.

Tries start from a savestate taken after the chosen steps, and end as soon as they succeed.

Not done yet: turbo speed, loadable combo file, rhythm screen.
