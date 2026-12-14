# Vent corpus: The Golden Treasury

The vents eject these poems as food (D246): each `.txt` file is one energon object, its bytes the poem's text.

## Source

Francis Turner Palgrave, ed., *The Golden Treasury of the Best Songs and Lyrical Pieces in the English Language* (first edition 1861), from the Project Gutenberg plain-text edition, eBook #19221 (https://www.gutenberg.org/ebooks/19221). The poems and the anthology are in the public domain. With thanks to Palgrave, to the poets, and to Project Gutenberg's volunteers (this edition was produced by James Tenison).

The source file is kept at `datasets/poetry/TheGoldenTreasury.txt`.

## How the files were made

`tools/corpus/split_golden_treasury.py` splits the anthology into its 288 numbered poems, one file each. We did not copy Project Gutenberg's header, footer or licence text. Palgrave's dedication, preface, book summaries and notes are left out.

- **File format:** the title, the author, a blank line, then the poem with its indentation. No poem text was edited.
- **File names:** `NNN-title.txt`, where NNN is Palgrave's poem number.
- **Untitled poems** (several sonnets, for example) take their first line as their title.
- **Further parts of a poem** (Palgrave's "93.--II.") are titled after the poem they follow, for example "The Poetry of Dress II".

`index.csv` links each file to its poem: number, book (1 to 4), title, author, file, size in bytes, and the line range in the source file.

To rebuild, from the repository root:

```
python tools/corpus/split_golden_treasury.py datasets/poetry/TheGoldenTreasury.txt data/corpus/poems
```
