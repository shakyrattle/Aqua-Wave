# Aqua Wave in other languages

English is in the app's code. Each file here is one other language, built into the app: `fr` French, `es` Spanish, `de` German, `it` Italian, `ja` Japanese. They were written with the help of AI. A native speaker has confirmed the French; the others haven't been read by one yet, so corrections are very welcome, as an issue or a pull request.

## How a file works

A line starting with `= ` is the English text, exactly as in the code. The line under it is the translation:

```
= Added %d songs to "%s".
%d titres ajoutés à « %s ».
```

- Keep `%s`, `%d` and the like, all of them and in the same order: the app puts names and numbers there.
- Keep it short, above all for buttons and labels. A text too long for its place is drawn smaller, then cut.
- Spaces at the start or end of the English text matter (` (track %d)`).
- A text that isn't in the file stays in English.
- `zero = one` near the top is for languages where nought takes the singular ("0 titre").
- Lines starting with `#` are notes.

`make lang` checks every file: texts the code no longer has, `%` parts that differ, and what is missing.

The computer page, the changelog, the credits and the names of most visualizers are in English for now.

## Adding a language

Add its file here, its name to `LANGUAGES` in the [Makefile](../Makefile), an entry in [lang.h](../source/lang.h) and [lang.c](../source/lang.c), and its file in `apply_language` ([app.c](../source/app.c)), where the console's own language is also matched. The 3DS's system font has Latin, Greek, Cyrillic and Japanese letters.
