# Diagnostyka przed wdrożeniem map pogodowych

Etap przed implementacją map. Żaden z poniższych testów nie dodaje ekranu mapy do zwykłego firmware, nie zmienia partycji ani orientacji LCD. Środowiska eksperymentalne nie budują się przy domyślnym `pio run`.

Wyniki fizycznych pomiarów i ograniczenia konkretnej płytki są w [raporcie sprzętowym](WEATHER_MAPS_HARDWARE_TESTS.md).

## Standardowy firmware

- **Debug → Sprzęt** pokazuje model i rewizję CPU, liczbę rdzeni i taktowanie, flash, firmware/slot OTA, heap, DMA, PSRAM, LittleFS, uptime, minimalny zapas stosu zadania głównego i przyczynę restartu. **Dane** wraca do istniejącej diagnostyki pogodowej.
- UART **115200**: `[DIAG]` wypisuje sprzęt i LittleFS przy starcie, a `[MEM]` rozmiary w bajtach. `heap` i `psram` mają kolejność **wolne/całość**. `min` to minimum heap od rozpoczęcia działania systemu, `largest` największy wolny blok wewnętrzny 8-bit, `dma` wolne bajty pamięci wewnętrznej dostępnej dla DMA, `stackMin` to high-water mark stosu `loopTask` w bajtach. Dane LittleFS są dostępne po udanym montowaniu; zero PSRAM i `psramFound=0` nie identyfikują fizycznego modułu, tylko stan widziany przez ten firmware.
- Próbki `[MEM]` pojawiają się raz na minutę oraz przed i po rzeczywistych pobraniach bieżącej pogody, prognozy, AQI, PAA/BfS, próbach połączenia i skanu Wi‑Fi oraz przy zdarzeniach OTA. `ntp-config` mierzy zlecenie synchronizacji SNTP, nie asynchroniczną wymianę pakietów NTP. Nie dodano cyklicznych prób HTTP ani pobierania danych map.

## Eksperymenty na tym samym urządzeniu

```powershell
pio run -e esp32-3248s035c-serial-com10
pio run -e map-diag-sd
pio run -e map-diag-png
pio run -e map-diag-https
pio run -e map-diag-integrated
```

Wgrać tylko wariant testowany w danej chwili, przez sprawdzony port seryjny, i otworzyć monitor 115200. Nie jest potrzebne ponowne wgrywanie LittleFS, jeśli urządzenie ma już pakiet czcionek projektu. Komendy testowe są aktywne tylko w odpowiednim eksperymencie i nie startują automatycznie.

| Środowisko | Uruchomienie i oczekiwany wynik |
|---|---|
| `map-diag-sd` | Wysłać `s`. Ekran **Debug → Sprzęt** jest wymagany tylko dla dodatkowego sprawdzania LCD i dotyku. Test montuje kartę bez formatowania, wypisuje typ/pojemność oraz przestrzeń systemu plików. Tworzy wyłącznie swój losowo nazwany plik w katalogu głównym z `O_CREAT \| O_EXCL`, zapisuje 256 KiB dla każdej dostępnej wielkości bloku (1/4/16/64 KiB), synchronizuje, czyta i sprawdza każdy bajt. Wartości KiB/s nie obejmują generacji danych ani walidacji; zapis obejmuje synchronizację. Próba kończy się usunięciem tylko swojego pliku. Zbyt mało ciągłej pamięci pomija większe bloki i daje `PARTIAL`. Brak karty, błąd lub brak miejsca nie zmienia bootu stacji. Nie wyjmować karty w trakcie zapisu; po zaniku zasilania komunikat o utworzeniu pliku umożliwia rozpoznanie własnego pliku testowego. |
| `map-diag-png` | Wysłać `p` (podgląd RGBA) albo `i` (podgląd indeksowanego PNG); firmware sam otworzy **Debug → Sprzęt**. Każda komenda wykonuje pomiar bez TFT dla indexed 4-bit+tRNS, indexed 8-bit+tRNS i RGBA 8-bit, potem test składu i wypychania 256 wierszy RGB565 do TFT. UART pokazuje rozmiar instancji, osobno czas całego dekodowania/składu oraz czas zapisów TFT, próbki heap i zgodność sumy kontrolnej z niezależnym obrazem referencyjnym. Test warunku niedostatecznej pamięci stosuje deterministycznie ograniczony budżet; nie próbuje zająć całego heap. Jeżeli sprzęt rzeczywiście ma za mało RAM lub zbyt mały ciągły blok, dekoder kończy się bez alokacji. Podgląd zamyka powrót do zakładki **Dane** albo zmiana ekranu. |
| `map-diag-https` | Po połączeniu Wi‑Fi i synchronizacji zegara wysłać `h`. Tester mierzy osobno DNS i próbę TCP, następnie nowe połączenie **TCP + negocjacja TLS w jednym wywołaniu Arduino `connect()`**. Niezależny timer próbuje mierzyć pamięć co 10 ms; krótsze skoki mogą zostać pominięte. Test pobiera manifest i kafelek RainViewer i LibreWXR oraz `clouds_new` dla stałych współrzędnych. OpenWeather jest pomijane bez lokalnego klucza; URL z kluczem nie trafia do UART, a przekierowania są wyłączone. |
| `map-diag-integrated` | Po synchronizacji zegara wysłać `r`. Test pobiera manifest i pojedynczy kafelek 256 × 256 RainViewer. Zamyka połączenia i dopiero potem dekoduje oraz wysyła wiersze RGB565 do TFT na tle szachownicy. Nie dodaje docelowego ekranu ani animacji. |

### microSD: niezależny SPI i test współbieżności

TFT_eSPI wybiera dla tego buildu VSPI (brak flagi `USE_HSPI_PORT`); jego linie to 12/13/14/15/2. Test używa **HSPI 10 MHz** i wymusza sprawdzenie konfliktów pinów przy kompilacji: CS 5, MOSI 23, CLK 18, MISO 19, oddzielone także od GT911 (33/32/21/25), LCD BL (27), RGB (4/16/17) i LDR (34). To potwierdza konfigurację programu. Obsada slotu, numeracja jego wyprowadzeń i stan CS podczas bootu wymagają realnego testu (GPIO5 jest pinem strapującym klasycznego ESP32).

Przez dodatkowe 5 s po pomiarach trwa odczyt karty. Pozostać na **Debug → Sprzęt**, obserwować migający kwadrat i dotknąć ekranu. UART podaje liczbę zapisów do LCD, odpytań dotyku i aktywnych próbek. Liczniki świadczą o współbieżnej obsłudze; poprawny wygląd LCD oraz precyzję dotyku potwierdza obserwacja na płytce. Narzędzie nie stwierdza zaliczenia testu dotyku bez dotknięcia.

### PNG: czy warto stosować lżejszy dekoder

Próby publicznych kafelków dla tego samego regionu: **RainViewer RGBA 8-bit, 334 B**, **LibreWXR indeksowany 4-bit, 185 B**, oba bez Adam7. To próbki, nie gwarancja formatów ani limitu rozmiaru. Dla OpenWeather format zmierzy test z ważnym kluczem. W testach produkcyjnych warto zebrać też większe pliki przy rzeczywistych opadach.

Przypięty [PNGdec 1.1.7](https://github.com/bitbank2/PNGdec/releases/tag/1.1.7) potrafi oddawać wiersze z RGBA i spakowane indeksy palety, co wykorzystuje benchmark. Syntetyczne obrazy i ich referencję można odtworzyć przez `python tools/generate_png_diag_fixtures.py`. Lżejsza ścieżka warta pomiaru to [uzlib](https://github.com/pfalcon/uzlib) z własną bardzo wąską obsługą PNG: sekwencje IDAT, filtry PNG, PLTE/tRNS dla 4 i 8 bitów oraz RGBA8. Przy standardowym oknie DEFLATE 32 KiB nie zejdziemy jednak do kilku KiB, a retest integralności, błędów i przypadków brzegowych jest kosztem własnego dekodera. Można również zmierzyć kompilację PNGdec ograniczoną do szerokości 256 zamiast dokładać nowy parser. Na tym etapie nie wdrażano ani nie benchmarkowano alternatywnego dekodera.

### HTTPS: zwalnianie zasobów przed dekodowaniem

Jedna sesja naraz, jawna lista domen, TLS z SNI i [ISRG Root X1](https://letsencrypt.org/certs/isrgrootx1.pem) (łańcuchy czterech domen sprawdzone z komputera); błąd czasu/certyfikatu kończy próbę, nie następuje przełączenie na niezabezpieczony tryb. Maksymalne przyjęte ciało: 8 KiB dla manifestu, 32 KiB dla kafelka. W teście HTTP i TLS są zamykane i niszczone przed logiem `tls-released` oraz odczytem IHDR z zachowanego skompresowanego bufora. Nie ma globalnego klienta ani dekodera w tej kompilacji. To sprawdza kolejność i pozostający heap; nie oznacza, że sterownik Wi‑Fi/DNS usunie każdy systemowy cache, ani nie zastępuje przyszłego pomiaru TLS i PNG w jednej sesji testowej.

## Wyniki weryfikacji bez płytki

| Środowisko | RAM statyczny | Aplikacja wg linkera | Gotowy firmware.bin |
|---|---:|---:|---:|
| `esp32-3248s035c-serial-com10` | 80 528 B | 1 192 321 B | 1 198 064 B |
| `map-diag-sd` | 80 676 B | 1 224 677 B | 1 230 432 B |
| `map-diag-png` | 80 528 B | 1 220 661 B | 1 226 416 B |
| `map-diag-https` | 80 568 B | 1 200 501 B | 1 206 256 B |

Wszystkie cztery kompilacje zakończone poprawnie. Wariant PNG wraz z obrazami i harness’em zwiększa obraz aplikacji o **28 352 B** względem buildu z samą diagnostyką. Z docelowego ELF: **`sizeof(PNG) = 45 732 B`**; instancja jest na heap, dlatego nie widać jej w RAM statycznym. Dodatkowy bufor wiersza to 512 B. Ograniczenie szerokości dekodera z ustawionych domyślnie 320 do 256 pikseli oszczędziłoby najwyżej ok. 0,5 KiB przed wyrównaniem; nie usuwa okna DEFLATE 32 KiB.

Niezależna kompozycja PNG na komputerze (System.Drawing) potwierdziła referencję `20571dc5` (FNV-1a z RGB565) dla każdego z trzech syntetycznych obrazów. To nie jest wykonanie PNGdec na ESP32.

## Pomiar bazowy na COM15

Standardowy firmware wgrano z `--upload-port COM15`, bez kasowania NVS i bez ponownego wgrywania LittleFS. UART działał z prędkością 115200. `esptool` wykrył ESP32-D0WD-V3 v3.1 (2 rdzenie, 240 MHz) i 4 MiB Flash. Firmware podał tryb Flash DIO, 40 MHz, obraz 1 198 064 B i slot OTA 1 310 720 B. LittleFS: 1 441 792 B pojemności, 745 472 B zajęte, 696 320 B wolne.

| Próbka UART | Uptime | Heap wolny / całkowity | Minimum heapu | Największy blok wewn. | Wolna DMA | Min. zapas stosu |
|---|---:|---:|---:|---:|---:|---:|
| `startup ready` | 21 s | 185 912 / 280 796 B | 179 784 B | 110 580 B | 145 528 B | 4 892 B |
| `current-weather before` | 37 s | 186 136 / 280 892 B | 175 556 B | 110 580 B | 145 752 B | 4 892 B |
| `current-weather after` | 37 s | 185 528 / 280 780 B | 175 556 B | 110 580 B | 145 144 B | 4 892 B |
| `periodic sample` | 137 s | 191 852 / 280 988 B | 175 556 B | 110 580 B | 151 468 B | 4 892 B |

`psramFound() = false`, PSRAM 0/0 B w tych próbkach: przy planowaniu pamięci map nie należy zakładać dostępności PSRAM. Operacja pogody trwała 97 ms; same próbki przed/po nie potwierdzają wyniku HTTP ani chwilowego zużycia pamięci. Przyczyna restartu z tego pomiaru to `power on`, po ponownym uruchomieniu na potrzeby odczytu UART.

## Dane do zebrania z płytki

1. Dłuższy pomiar obejmujący 2–3 cykle `[MEM]`: z trzema miastami, z wyłączonym trzecim, podczas zmiany ekranu oraz przy połączeniu i utracie Wi‑Fi.
2. Log microSD bez karty, z kartą i po dotknięciu ekranu w czasie odczytu. Nie formatuj karty na potrzeby testu.
3. Log PNG dla `p` i `i`, porównanie obrazów na LCD i kontrola, czy `released` zbliża się do stanu sprzed alokacji.
4. Log HTTPS po synchronizacji zegara, po powrocie łącza oraz (jeśli dostępny) z ważnym kluczem OpenWeather. Porównać `before-tls` z `tls-released` i największym blokiem wymaganym przez dekoder.

Wyniki sprzętowe należy oddzielić od kompilacji i testów publicznych endpointów z komputera. Diagnostyka jest przygotowaniem do kolejnej decyzji; nie ustala docelowej liczby klatek animacji.
