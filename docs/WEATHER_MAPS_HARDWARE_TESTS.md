# Testy sprzętowe przed wdrożeniem map

Testy na ESP32-D0WD-V3 v3.1, 4 MiB Flash, bez PSRAM dostępnej dla firmware. Bazowy pomiar stacji opisano w [diagnostyce map](WEATHER_MAPS_DIAGNOSTICS.md#pomiar-bazowy-na-com15). Testy nie wdrażają ekranu map ani animacji.

## Metoda

- COM15, UART 115200. `esptool verify_flash` potwierdził tablicę partycji i obraz metadanych startowych `boot_app0`. Wgranie przez `write_flash 0x10000` obejmuje tylko aplikację w slocie `app0`, bez zapisu NVS, LittleFS, metadanych OTA i tablicy partycji. Nie używano publikacji OTA.
- [Rejestrator UART](../tools/record_map_diag_uart.ps1) zachowuje wszystkie odebrane bajty w `logs/weather_maps_<test>.log`; terminal pokazuje tylko linie diagnostyczne. Pliki `.log` są lokalne i mogą zawierać dane o konfiguracji sieci.
- `heap` to aktualne wolne bajty; `min` to historyczne minimum od bootu, nie minimum konkretnego etapu. `largest` to największy ciągły wolny blok wewnętrzny w chwili pomiaru. Próbki fazowe nie gwarantują uchwycenia pojedynczej krótkotrwałej alokacji.

## microSD

**PASS dla pamięci masowej.** `map-diag-sd` (1 230 784 B obrazu) przez COM15 zamontował kartę SDSC o pojemności 1 973 420 032 B. System plików zgłosił 1 968 177 152 B łącznie, 1 968 111 616 B wolnych przed próbą. Pełny przebieg: `logs/weather_maps_sd.log`, wpisy od `microSD before-worker` do `microSD worker-released`.

| Blok | Zapis z synchronizacją | Odczyt | Integralność |
|---:|---:|---:|---|
| 1 KiB | 12 KiB/s | 611 KiB/s | PASS |
| 4 KiB | 572 KiB/s | 854 KiB/s | PASS |
| 16 KiB | 478 KiB/s | 937 KiB/s | PASS |
| 64 KiB | 471 KiB/s | 950 KiB/s | PASS |

Każda próba przesłała 256 KiB. Pierwszy zapis rozszerzał nowy plik, pozostałe nadpisywały ten sam zakres; nie można przypisać całej różnicy szybkości rozmiarowi bloku. Plik testowy usunięto zgodnie z `result=PASS`. Nie jest to pomiar całkowitego czasu trafienia w cache ani gwarancja dla innych kart.

Przed uruchomieniem zadania: 185 208 B wolnego heapu i blok 110 580 B. Z otwartym plikiem i buforem 64 KiB: 101 932 B wolnego i blok 47 092 B. Minimum od bootu spadło w trakcie do 99 436 B. Po demontażu karty: 184 964 B, blok ponownie 110 580 B. Po zwolnieniu zadania: 191 520 B, blok 110 580 B. W tle działała reszta firmware, więc różnice odczytów nie są dokładnym rozliczeniem pojedynczych alokacji, ale nie widać utraty dużego bloku RAM.

Usterka panelu tej sztuki uniemożliwiła wejście do **Debug → Sprzęt**; użyto `s` z UART bez dotyku. Test współbieżności LCD, dotyku i microSD oraz próba bez karty są niezweryfikowane. Do osobnego testu współbieżności na sprawnej sztuce: otwórz **Debug → Sprzęt** przed `s`, a podczas migania kwadratu stuknij 2–3 razy w środek wyświetlacza.

## PNG

**PASS.** `map-diag-png` (1 226 464 B obrazu) z poleceniami `i` i `p` z UART sam przechodzi do **Debug → Sprzęt**. Użytkownik potwierdził wyświetlenie obrazu bez użycia panelu dotykowego. Pełny przebieg: `logs/weather_maps_png.log`.

| Obraz 256 × 256 | Dekodowanie i alfa, bez LCD | Łączny czas z LCD | Transfer do TFT |
|---|---:|---:|---:|
| 4-bit indeksowany + tRNS | 30,785–31,685 ms | 87,169–87,531 ms | 56,192–56,244 ms |
| 8-bit indeksowany + tRNS | 30,801–31,079 ms | nie mierzono | nie mierzono |
| RGBA | 33,742–33,945 ms | 90,463 ms | 56,211 ms |

We wszystkich próbach otrzymano 256 wierszy i kontrolną `20571dc5` po kompozycji alfa. Instancja dekodera: 45 732 B; log pokazuje spadek dostępnego heapu o 45 748 B po alokacji. W próbie RGBA było 181 492 B wolnego przed i po, 135 744 B zaraz po alokacji i co najmniej 133 420 B wolnego według próbek wierszy. Największy blok wrócił z 65 524 B do 110 580 B. Odmowa przy sztucznie zaniżonym budżecie pamięci: PASS. To nie jest pomiar podczas rzeczywistego wyczerpania heapu.

## HTTPS

**PASS.** Pięć odpowiedzi HTTP 200 po zweryfikowanym TLS; pełne dwa przebiegi w `logs/weather_maps_https.log`. Pierwszy potwierdził łączność i formaty, ale pętla UI nie zbierała dość próbek RAM. Poniżej drugi przebieg z niezależnym timerem co 10 ms i firmware 1 206 448 B.

| Żądanie | DNS | TCP bez TLS | TCP + TLS | Największy zmierzony ubytek heapu w TCP + TLS | Ciało |
|---|---:|---:|---:|---:|---:|
| RainViewer, manifest | 40 ms | 39 ms | 5 400 ms | 55 288 B | 818 B |
| RainViewer, PNG RGBA8 | 35 ms | 45 ms | 5 309 ms | 55 480 B | 334 B |
| LibreWXR, manifest | 42 ms | 26 ms | 5 275 ms | 53 956 B | 2 189 B |
| LibreWXR, PNG indeksowany 1-bit | 1 ms | 41 ms | 5 211 ms | 53 896 B | 169 B |
| OpenWeather `clouds_new`, PNG RGBA8 | 29 ms | 25 ms | 5 296 ms | 53 760 B | 3 713 B |

Podczas negocjacji zebrano po 521–540 próbek. Najmniej wolnego heapu w próbkach z całego cyklu: 89 100 B przy HTTP GET dla OpenWeather; globalne minimum heapu: 84 752 B. W negocjacjach kafelków najmniejszy zaobserwowany największy blok wyniósł 45 044 B, mniej niż instancja PNGdec (45 732 B). Po zamknięciu TLS i przed zwolnieniem bufora kafelka blok wracał do 77 812 B, a po całej serii do 110 580 B. Podane ubytki to pomiar operacji, nie gwarantowana maksymalna alokacja samej biblioteki TLS. Rozmiary i formaty kafelków zależą od danych; w pierwszym przebiegu LibreWXR zwrócił indeksowany PNG 2-bit. Test PNG na urządzeniu nie weryfikował kompozycji takich plików 1- i 2-bitowych.

## HTTPS → PNG → TFT

**PASS w UART i na LCD.** `map-diag-integrated` (1 232 592 B obrazu), polecenie `r`. Manifest 818 B i rzeczywisty kafelek RainViewer 334 B. Oba żądania HTTP 200 po weryfikacji TLS. Po zamknięciu TLS zadanie sieciowe przekazało do pętli UI skompresowany obraz; PNGdec zwrócił 256 wierszy, RGB565 `190e9dc5`, a log zakończył się `cycle=PASS`. Użytkownik potwierdził wyświetlenie kafelka i pozostawanie podglądu na LCD; wariant celowo nie wygasza podglądu po pomiarze. Pełny przebieg: `logs/weather_maps_integrated.log`.

| Etap | Wolny heap | Największy wewnętrzny blok |
|---|---:|---:|
| Przed zadaniem sieciowym | 185 684 B | 110 580 B |
| Negocjacja TLS dla kafelka, minima z próbek | 83 180 B | 40 948 B |
| Po zamknięciu TLS dla kafelka | 147 408 B | 77 812 B |
| Przed alokacją dekodera | 152 284 B | 77 812 B |
| Po alokacji dekodera | 106 536 B | 32 756 B |
| Po zwolnieniu kafelka i dekodera | 185 112 B | 110 580 B |

Minimum wolnego heapu od startu wyniosło 74 752 B. Skompresowany plik miał 334 B, ale bufor testowy rezerwował 32 KiB. Po dekodowaniu pozostało o 572 B mniej wolnego heapu niż przed zadaniem, z przywróconym największym blokiem. To pojedynczy cykl, nie test długotrwałego wycieku lub fragmentacji. Otwarcie, przygotowanie obszaru LCD, dekodowanie i rysowanie zajęły 160,440 ms, w tym 46,970 ms na transfer samych wierszy. Handoff nastąpił przy uptime 58 s, a pętla UI rozpoczęła dekodowanie przy 71 s; oczekiwanie nie jest wliczone w te czasy.

## Wniosek dla cache

microSD nadaje się do dalszych prób z cache skompresowanych kafelków. Porcje 4 KiB dały odczyt 854 KiB/s, więc punktem startowym dla cache może być bufor I/O tej wielkości. Benchmark współdzielił jeden bufor 64 KiB między próbami, dlatego koszt pamięci wariantu z alokacją tylko 4 KiB wymaga osobnego pomiaru. Pomiar potwierdza sekwencję HTTPS → zamknięcie TLS → PNG → TFT dla jednego kafelka RainViewer bez PSRAM. Nie uzasadnia równoległej alokacji TLS i dekodera, przechowywania klatek w RAM ani założenia docelowej liczby klatek. Współbieżność LCD, dotyku i SD pozostaje do sprawdzenia na sprawnej sztuce.
