# The game data folder

The releases hold no game files. Make the data folder from your own copy of Tony Hawk's Pro Skater 2 (PC), on an
x86-64 Linux PC with the Linux launcher of this source (`opentony`, built as in the repository's README).
`<game>` is the folder with `THawk2.exe` and `ALL.PKR`.

1. `opentony --root <work> --game-dir <game> --prepare`
2. Into an empty folder copy:
   - from `<work>/Data/Unpacked/`: `thawk2_static.img`, `data/`, `data.stamp`, `static.stamp`
   - from `<game>/`: `ALL.PKR`, `Music/`, `med/`
3. Create an empty file `empty.tsv` in it.

On the R36S this is `ports/thps2/data/`. On Android copy the folder to the phone and pick it in the app.
