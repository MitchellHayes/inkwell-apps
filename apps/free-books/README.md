# Free Books for Inkwell

Browse, search and download Project Gutenberg's books on a jailbroken Kindle running [Inkwell](https://github.com/pragyaangaur/inkwell).

The app fetches Project Gutenberg's [weekly catalog](https://www.gutenberg.org/ebooks/offline_catalogs.html) once, about 6 MB, and keeps it on the Kindle. Browsing and searching then work without Wi-Fi. A book is downloaded only when you tap **Download**. Read it in Inkwell's Books, where it shows up with the rest.

- **Search** by title, author or subject. Accents don't matter, and part of a word will do.
- **Shelves** are Gutenberg's own categories. Each can be searched, and sorted by title, author or date.
- **Queue** a book with or without Wi-Fi, then download everything queued in one tap. If a download finds no Wi-Fi, the book is queued for you.
- **Delete** a downloaded book from its page. It shows which file it will delete, and asks first. That file's reading place, highlights and notes in Books go too, as they do when you delete it in Books. If you have several copies, you pick one from a list that shows how far you got in each and what you highlighted. The others stay, with their notes.
- **Start here** is a list of well-known books.
- **Update** fetches a newer catalog. Nothing updates by itself.

Books are saved in `documents/Free Books`. A download never replaces a file that is already there: the app offers to save it under another name. To change that, open **My books** and tap **Save folder**. It offers `documents` and the folders up to two deep in it, since those are the ones Books looks in. You can also move books around in there, but keep the `(pg1342)` in the name, which is how the app knows them.

| | | |
|---|---|---|
| ![The first page](docs/home.png) | ![A book](docs/book.png) | ![The queue](docs/queue.png) |

## Installing

It needs a Paperwhite 4 with Inkwell 1.9.0. In Inkwell's Terminal, or over SSH:

```sh
inkwell-apps catalogs add https://raw.githubusercontent.com/MitchellHayes/inkwell-apps/main/catalog
inkwell-apps install free-books --yes --unreviewed
```

## Over SSH

The program is `/usr/local/apps/free-books/freebooks`:

```sh
freebooks --update           # fetch the catalog
freebooks --check "h g wells"
freebooks --get 35
freebooks --queue            # download what's queued
```

## Building

From the top of the repository, `./build.sh free-books` and `./test.sh free-books`. The tests use a small part of the catalog, or all of it if you give them [pg_catalog.csv](https://www.gutenberg.org/cache/epub/feeds/pg_catalog.csv).

## Notes

This app is not affiliated with Project Gutenberg. Their books are in the public domain in the USA; elsewhere, check your local law.

MIT licensed. `LICENSES.txt` has the notices for the code built into the program. This app was written with Claude.
