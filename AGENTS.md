# LibreDrop: notes for AI agents

## Driving the window
While the window is open: `LibreDropCLI --remote COMMAND [arguments]`; the answer is JSON (`ok`, or `error` with `choices`).
`--remote help` lists all commands with an example. Exit code: 0 done, 1 refused, 2 no window.

    LibreDropCLI --remote open drop.mkv
    LibreDropCLI --remote wait 120
    LibreDropCLI --remote results

Nothing is changed while a dialog is open. On the sign-in page only `user` works (`user NAME`). Existing files are replaced only with `--replace`.
An argument with a space needs quotes: `sample "Glass A" "notes=washed twice"`.
The camera driver's own dialog (`camera driver`, Windows) is opened, but can only be used by hand.
A new control needs a command in `src/gui/remote.cpp` (`add`, `bind`); `test_window driven` fails otherwise.
