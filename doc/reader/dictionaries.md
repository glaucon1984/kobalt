# Dictionaries

- Hold a word for 500 ms to look it up in an installed dictionary. The definition opens in a sheet across the screen, on the half away from the word. On a screen shorter than 3.4 inches, the sheet grows to up to 62% of the height so a definition has room, but it never covers the word.
- Dictionary lookup accepts individual Han characters in Chinese and Japanese text. It uses Unicode boundaries, not a Japanese morphological dictionary, so it does not infer compound words.
- Hold a word in a definition until it is outlined, then release to look it up in the same sheet. Tap Back to return to the previous definition, with its page and word selection restored. The original book selection stays in place while you move between definitions.

- If the page or text layout changes during a hold, Kobalt discards the old lookup target.
  - The long hold does not turn a page or open the reading menu; release and hold the word on the new page. A decoded image that leaves the text layout unchanged preserves the hold and any word selection already in progress.
  - Short taps and swipes keep their normal navigation behavior during page updates. Cancelling the contact prevents later lookup and navigation from it.

The definition opens first unless Plugin answers first is on. [Lua plugins](../plugins.md) are asked about the same word at the same time and never delay it. Each plugin that answers adds an entry, named after the plugin, under a Plugins heading at the end of the dictionary chooser, and a dot appears at the top right of the chooser's dictionary icon. Only that button is redrawn, so the definition keeps its pixels. Choosing a plugin entry shows its card in the sheet, with the chooser and close in its header. Choosing the dictionary that was shown returns to the same definition without looking it up again, and choosing another dictionary looks the word up in it as usual. The chooser always lists the definition the sheet opened with, even without an installed dictionary. A plugin choice is never saved: every lookup opens on the definition. A submitted edit asks the plugins again for the new word.

With Plugin answers first, in Settings > System > Plugins, a lookup opens on a plugin's card when a plugin answers the word. The sheet then stays closed while the plugins are asked, for at most 300 ms, and opens on the card of the first plugin that answers, so the definition is never drawn. The chooser marks the plugin and leads to the definition, which was looked up when the sheet opened. A word that no plugin answers opens on its definition as soon as the last plugin has returned. When the 300 ms pass first, the sheet opens on the definition and a card that arrives later joins the chooser as usual. A submitted edit follows the same rule: the sheet keeps its content until the new word's card or definition is ready. A page tap, a new selection, hiding or suspension during the wait ends the lookup. The choice is off by default, applies when Settings closes, and changes nothing while no plugin of the open book answers lookups. A card that arrives after the sheet closed, the page changed, a new word was selected or the app was suspended is dropped.

A word held inside a definition opens on its own definition at once, also with Plugin answers first, and plugins are asked about it as for any lookup, so their cards join the chooser. Back returns to the earlier definition and asks the plugins about that word again. A plugin's card has no word lookup of its own. Going back or holding a word gives up a lookup that still waits for a plugin.

## Downloaded dictionaries

- Dictionary downloads are disabled on Kobo, and its settings omit the Lookup tab.
  - Kobo lookup uses Nickel's installed dictionaries, including dictionaries in `.kobo/custom-dict`. Standard and custom dictionaries remain separate choices when they share a language suffix.
  - Custom choices keep Nickel's custom label and are saved by file path, so installing or removing the standard dictionary does not change the selected custom dictionary.
  - Lookup uses the installed entry shown in the selector even when Nickel lists an uninstalled standard dictionary with the same language suffix. The Kobo reader does not start the download manager.

- Kobo also scans `.adds/kobalt/dictionaries` when a book opens.
  - Unpack matching `.ifo`, `.idx` and `.dict.dz` files there, with optional `.syn`, `LICENSE` and `ATTRIBUTION` files. Subfolders are supported. The supported format is StarDict 2.4.2 with `sametypesequence=h`. Valid dictionaries appear alongside Nickel dictionaries in the lookup selector.
  - Close and reopen the book after adding, replacing or removing files. Kobalt writes derived indexes beside the dictionary files and refreshes them when file sizes or modification times change. Invalid dictionaries are omitted. No folder setting or download is required.

- Android also accepts user-supplied dictionaries through [Resource Folders in Library](android.md#resource-folders). These remain separate from downloaded dictionaries.

- On desktop and Android, open the Lookup tab below Styling in settings to install and remove downloaded dictionaries from one paged list.
  - Dictionaries for the book's language appear first, followed by other languages. Monolingual dictionaries come before translations. Get opens a confirmation with the dictionary name, download size and license. Download starts the transfer; Cancel leaves it uninstalled.
  - A circle in the Stop button shows download progress without changing the row height. Section headers have a gray background, and a divider separates the storage footer. Remove asks for confirmation before deleting an installed dictionary.
  - The footer shows space used and available. The catalogue contains the dictionaries from DanielGregorini's [koreader-dicts](https://github.com/DanielGregorini/koreader-dicts) release v1.2.0. Downloading requires an internet connection.

- Downloads run in the background and can be cancelled.
  - Kobalt checks the release's SHA-256 digest before installing. Failed or cancelled installs do not become available for lookup. Licenses and attribution stay with the downloaded files on user storage.
  - Lookup shows one short Dictionary sources line below the definition, with source project names from the archive metadata. The line shortens with an ellipsis if it does not fit.

- Tap the pencil beside the lookup word to edit the word or phrase.
  - The sheet moves above the platform keyboard and keeps the definition visible. Edit the query in its existing header, keeping the heading’s typeface and size. A hint below the field explains the action.
  - The check mark or Return updates the lookup in the selected dictionary. Blank queries cannot be submitted. X or Escape cancels editing and keeps the current definition. Editing does not change the selected passage or reading position.
  - Closing the lookup, hiding the reader or selecting another passage discards an unfinished edit.

- Tap the magnifying glass beside the pencil in the lookup header to close the definition and search the current book.
  - The search field contains the current lookup word or phrase, including a submitted edit, and results load without opening the keyboard. Cancelled edits keep the previous lookup term. Search in book is hidden while editing.
  - The pencil, search and My Words actions use compact 96-pixel cells at 300 ppi. The dictionary selector is also narrower. Close keeps its usual width: 118 pixels, or 96 on a window narrower than 3.4 inches.
  - The dictionary's name wraps or shortens before the lookup word does. The action is available even when no definition was found. Selecting a result and Return to original position use the normal book-search controls.

- The lookup selector uses the same dictionary names and order. Tap the language icon with the down arrow in the header to open the choices. The button reserves space for the icon and arrow and keeps the same width for every dictionary and language.
- The list shows the dictionary names and marks the current choice. Its list overlays the definition without changing the definition layout or page count. The definition pager is hidden while the list is open, so only the selector pager is visible.
- Kobo entries with multiple parts of speech retain separate headings and definition lists. Lookup first uses an installed dictionary for the book's language, with monolingual dictionaries first, then platform dictionaries, then installed dictionaries for other languages.
- The dictionary chooser uses compact rows in two columns with a vertical divider when the screen is wide enough.
  - Narrow screens keep one column. Language headings span both columns, and the chooser opens at the selected dictionary. Dictionaries for the book's language come first under one heading, together with platform dictionaries and folder dictionaries that name no language; those for other languages follow under their own heading, whatever order the platform lists them in. Choosing another dictionary applies to that book. The choice is saved with the book and restored on reopening.
  - If the dictionary is unavailable, lookup uses automatic selection. Removing the chosen dictionary restores automatic selection. The StarDict reader uses the supplied inflection index and reads compressed definitions as needed.
  - It prefers exact spelling before a case-insensitive match, so an uppercase acronym does not replace a matching lowercase word. Kobo's built-in dictionaries are kept.

- My Words saves lookups that have a definition when automatic saving is enabled.
  - The book and checkbox button shows whether the current word is saved. Tap it to save or remove the word.
  - A brief message with a triangle pointing to the button confirms “Added to My Words!” or “Removed from My Words” after the change succeeds. It appears above the button when there is room, and below it otherwise.
  - Its triangle overlaps the button bar. On a narrow phone, these actions are in the lookup menu, and the message points to its menu button. Disabling My Words hides both actions and stops automatic saving. Existing saved words are kept.

- My Words opens with larger word labels in the reading typeface. The word view uses two columns when the screen has room for both at your interface text size, and one column otherwise.
  - Tap a word to open its definition, context and removal controls. Tap the list icon beside Sort for the detailed list, then the grid icon to switch back. The Words tab and All books share the choice while the reader is open.
