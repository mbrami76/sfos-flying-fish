# Contributing

Problems and suggestions are reported as issues. Code, comments and documents are written in English; SI units are used.

Every change names the requirements it serves and passes the host tests.

## Translations

Translations of the application into other languages are welcome. They are sent as a pull request with the `.ts` file or, by those who do not build the package, as an issue with the translated strings.

The application has 26 strings, listed in `app/translations/sfos-flying-fish.ts`. Only the application is translatable today: the web page, the log and the messages of the services are English only. It shows the language of the phone if a file for it is installed, and English otherwise.

To add a language, here German (`de`):

1. Copy `app/translations/sfos-flying-fish.ts` to `app/translations/sfos-flying-fish-de.ts`, set `language="de"` in its `TS` element, fill each `translation` element and remove its `type="unfinished"`.
2. Add the file to `TRANSLATIONS` in `app/app.pro`.
3. Add `%{_datadir}/%{name}/translations/%{name}-de.qm` to the file list in `rpm/sfos-flying-fish.spec`.
4. Build and install the package, set the language of the emulator to the new one in Settings, and check that no English text is left on the stopped and running screens, the cover and the notifications.

## AI-generated code

AI-generated code is accepted under the same rules as any other code: it is reviewed, tested and understood by the person submitting it, and it is compatible with the licence.
