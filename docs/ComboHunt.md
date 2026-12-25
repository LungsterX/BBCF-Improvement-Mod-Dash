# Combo hunt (first version, untested in game)

Finds the timing of each step of a combo in training mode.

1. Training mode: set characters, positions and counter hit. P1 on the left, facing right.
2. Open the TAS combo editor, open "Combo hunt", press "Start hunt".

The default route is Jin's `6B > 214C, dash, 3C`. Edit `BBCF_IM\ComboHunt\route.txt` to change it.

Results: `BBCF_IM\ComboHunt\results_<time>.csv`, one row per try.

- `gap`: frames waited between the previous step's last input and this step's input.
- `press_frame`: frame of the step's last input, counted from the saved start position.
- `earlier_gaps`: the gaps used for the steps before.

For each step every gap is tried. The search then follows the first working gap, and goes back to
the next one if a later step has none. It stops at the first full route, so it is not yet a full
map of every route.

Not done yet: full tree mapping, turbo speed, loadable combo file, rhythm screen.
