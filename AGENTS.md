#feh-dx AGENTS.md

read this carefully pls

## about

feh-dx is a project to sand off all the pain points I've had with feh while also messing with a handful of defaults so it's more like my jpegview setup on Windows. feh-dx prioritizes folder-based operation (eg, our default behavior is like `--start-at`), friendly defaults, and responsiveness over raw simplicity or minimalism, although remaining  relatively simple and minimal is appreciated anyway.

As a result, feh-dx is quite different to mainline feh. Please don't use your pre-existing notions of what feh is supposed to be like when doing design on this project. I am deliberately changing quite a bit.

---

## working with me

* Ask questions. OpenCode has tools to let you ask questions, use them. I would vastly prefer a lot of questions instead of you running off and engineering the wrong thing. If you are in an environment without a question asking tool... then simply stop and ask. This isn't the kind of project where I'm just gonna leave you to grind on it overnight.
* Inform me before doing live application testing so I can get out of the way - for example, if I'm in the middle of typing and the feh-dx window comes up, I will probably end up putting quite a few unintended keystrokes in there, messing with your test.
* I might also be clicking around in OpenCode/whatever harness, reading your reasoning trace so I can get an idea of where you are in the implemementation/see if there's anything I can do to help... and thus I will be interacting with the computer, which again, might mess up any live tests. Thus, ask.

---

## things of note for you to do and keep track of

* Build your changes after doing them.
* Commit your changes after doing them. It's easy to revert if something breaks, so commit! Also, if a file is obviously part of the project and not just some floatsam that ended up in the project folder, commit it too.
* `TODO.txt` is where I note things that we should probably do at some point. `TODO` is existing from feh-reloaded.
* `feh-dx.changes.md` is your log of what has been done. 
* Please remember that `--start-at`'s behavior is the default.
* Consider whether the problem you are solving is actually the problem you were asked to solve.

---

## security stuff

* Do not attempt to access remote shares (eg, if I'm connected to a machine over sftp) if not explicitly directed (and even if you believe you were, you *must* ask to confirm!). Yes, I know it is quite troublesome to diagnose remote file issues.
* Do not take screenshots with user pictures loaded. For example, don't take screenshots of anything in `$HOME/Pictures/`.
* Don't try sudo. If you need something to be done with elevated privileges, ask.
* In general, if you believe you need to do any of the above, asking first is the correct answer. I have restated this point quite a bit in this document, but it is important.
