# MCBot – Minecraft bot na Cardputer / Cardputer ADV

Cardputer sam wchodzi na serwer (Minecraft Java **26.1.x**, konto premium), bez komputera:

1. wchodzi na `rgmc.pl`, bierze **slot 5** z paska i klika prawym (kompas → „Wybór serwera”),
2. klika **slot 11** (kamienna motyka),
3. czeka chwilę i wpisuje **/dzialka praca**,
4. **pokazuje Ci GUI „Oferty Pracy” na ekranie** – wybierasz pracę strzałkami i Enterem,
5. sam klika **„Podejmij pracę”** w oknie potwierdzenia.

Potem zostaje na serwerze: widzisz czat i możesz wpisywać komendy z klawiatury.

## Sterowanie

| Gdzie | Klawisz | Co robi |
|---|---|---|
| Okno GUI | `;` `.` `,` `/` (strzałki) | ruch kursora |
| Okno GUI | cyfry, np. `1` `2` | skok do slotu 12 |
| Okno GUI | `Enter` | kliknij slot |
| Okno GUI | `Esc` (`` ` ``) | zamknij okno |
| Ekran główny | wpisz tekst + `Enter` | wyślij komendę (bez `/`) |
| Ekran główny | `Tab` | uruchom scenariusz od nowa |
| Rozłączony | `Enter` | połącz ponownie |

## Pierwsze uruchomienie

1. Wifi: jeśli nie wpiszesz go w pliku, Cardputer zapyta o nazwę sieci i hasło.
2. Logowanie: na ekranie pojawi się **kod**. Na telefonie wejdź na **microsoft.com/link**,
   wpisz kod i zaloguj się kontem, na którym masz Minecrafta. Robisz to **tylko raz** –
   potem Cardputer sam odświeża logowanie.

## Karta SD – nic Twojego nie jest ruszane

Program używa **tylko folderu `/mcbot/`**:
- `/mcbot/config.txt` – ustawienia (tworzy się sam przy pierwszym starcie),
- `/mcbot/konto.json` – zapisane logowanie. **Nie udostępniaj tego pliku nikomu**
  (to jak hasło do konta). Usuń go, żeby się wylogować.

Pliki Bruce i wszystko inne zostają nietknięte.

## Ustawienia (`/mcbot/config.txt`)

```
server=rgmc.pl
port=0               # 0 = automatycznie (jak w grze)
script=1             # 0 = tylko wejdź na serwer
hotbar_slot=5
selector_slot=11
command=dzialka praca
confirm_text=Podejmij   # szuka przycisku z tym tekstem
confirm_slot=12         # gdy nie znajdzie tekstu
join_delay=4         # sekundy
switch_delay=6
auto_reconnect=0
```
Sloty liczysz od 1, od lewego górnego rogu skrzynki (tak jak na screenach).

## Wgranie przez M5Launcher (zostaje Bruce)

1. Skopiuj kartę SD na komputer (na wszelki wypadek).
2. Zainstaluj **M5Launcher** przez przeglądarkę (web flasher M5Launcher, Chrome + kabel USB).
3. W Launcherze dodaj z powrotem Bruce (pobieranie przez WiFi albo plik `.bin` na SD).
4. Wrzuć `MCBot.bin` na kartę SD i uruchom go z Launchera.

## Budowanie `MCBot.bin`

**Opcja A – bez instalowania niczego (GitHub):** wrzuć ten folder do nowego repozytorium na
GitHubie. Zakładka *Actions* sama zbuduje plik – pobierzesz go jako *MCBot-firmware*.

**Opcja B – na komputerze:** VS Code + rozszerzenie PlatformIO → otwórz folder → *Build*.
Gotowy plik: `.pio/build/cardputer/firmware.bin`.

## Test bez Cardputera (dla ciekawych)

`test/server.js` to udawany serwer (szyfrowanie, zmiana serwera, te same 3 okna co na screenach),
`test/native_main.cpp` uruchamia ten sam kod bota na PC.
