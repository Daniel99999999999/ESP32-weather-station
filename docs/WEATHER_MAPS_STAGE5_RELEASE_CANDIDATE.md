# Mapy pogodowe — raport etapu V

## V.A — konfiguracja i zapas Flash

Wariant testowy: `weather-maps-stage5a`. To nie jest wydanie produkcyjne. Obecne mapy pozostają bez rozszerzeń: statyczne Chmury OpenWeather, radar historyczny RainViewer, radar historyczny i nowcast LibreWXR, cztery godziny Burz ICON-EU ręcznie. Bez zmian w GPIO, partycjach, `default_envs`, PSRAM, watchdogu i certyfikatach map.

| Ustawienie | Dostępne wartości | Domyślne |
|---|---|---|
| Dostawca radaru | RainViewer, LibreWXR | LibreWXR w następnym obrazie V.A (na testowym COM15: RainViewer) |
| Historia RainViewer | 3, 6, 9, 12, 13 klatek | 13 |
| Historia LibreWXR | 3, 6, 9, 12, 13 klatek | 13 |
| Prognoza LibreWXR | 0, 2, 3, 4, 6, 8 klatek | 8 |
| Burze | włączone, wyłączone | włączone |
| Siatka Burz | 4×4, 6×6, 8×8 | 4×4 |
| Interwał animacji | 500, 750, 1000 ms | 750 ms |

Menu: **Menu / Ustawienia → Mapy pogodowe**. Dotknięcie wiersza zmienia wartość, nawias podaje domyślną. Zmiana przerysowuje pojedynczy wiersz. Historia wybiera ostatnie N obserwacji, a nowcast najbliższe, niewygasłe czasy. Liczby są limitami, nie obietnicą kompletnych klatek. Zmiana konfiguracji przez menu zamyka dotychczasową sesję mapy; nie uruchamia pobierania historii ani nie przycina plików. Kolejne uruchomienie radaru sprawdza istniejący cache dla żądanego widoku i obowiązującej migawki. Wyłączenie Burz blokuje pobieranie; zakładka informuje o wyłączeniu, a lokalny podkład pozostaje dostępny.

UART 115200: `K` otwiera ustawienia z pogody lub mapy; `1`–`7` zmieniają po jednej opcji wg tabeli; `?` wypisuje wartości, `D` przywraca domyślne, `x` wraca do nadrzędnego menu, `m` otwiera mapę. Na radarze nadal działają `e` i `E` (to samo przełączenie RAM), na Burzach `4/6/8`, na radarze `S` zmienia interwał. Ustawienia ekranu i UART korzystają z jednego obiektu w RAM. `radarSrcV1` nie jest odczytywany, zapisywany ani usuwany przez kod map. Reset opcji jest operacją przypisania, bez operacji NVS, SD lub LittleFS.

### Rozmiary obrazów

Slot app0/app1 ma 1 310 720 B. Pomiary fizycznych plików binarnych, a nie samych sum sekcji raportowanych przez PIO:

| Build | firmware.bin [B] | Wolne [B] | RAM statyczny [B] |
|---|---:|---:|---:|
| IV, obraz referencyjny | 1 273 840 | 36 880 | 82 852 |
| IV, tylko całkowitoliczbowe `siscanf` | 1 263 936 | 46 784 | 82 852 |
| V.A, konfiguracja (bez nowych logów prób sieciowych) | 1 265 984 | 44 736 | 82 868 |
| V.A, konfiguracja i log prób sieciowych | 1 266 224 | 44 496 | 82 868 |
| V.A, końcowa korekta wyłączonych Burz, UART i glifu `x` | 1 266 416 | 44 304 | 82 876 |
| Następny V.A z domyślnym LibreWXR, tylko kompilacja | 1 266 416 | 44 304 | 82 876 |
| V.A z poprawkami gestów, stopki i motywem grafitowym, tylko kompilacja | 1 267 120 | 43 600 | 82 884 |
| Standard bez map: `esp32-3248s035c-serial-com10` | 1 189 152 | 121 568 | 80 536 |

Weryfikacja `firmware.map` i `xtensa-esp32-elf-nm -C -S --size-sort`: daty, IPv4 i nazwy plików cache wykorzystują wyłącznie całkowitoliczbowe/specyfikatory tekstowe; zastąpienie wywołań przez istniejący w ESP32 newlib `siscanf` wyeliminowało pełną implementację `__ssvfscanf_r` (~9,3 kB samego kodu symbolu). Parser liczb zmiennoprzecinkowych dla danych pogodowych pozostawiono bez zmian. Największe pozostałe bloki to m.in. formatowanie libc, stos Wi-Fi/TLS i rysowanie/UI. Biblioteka pogodowa kompiluje nieużywane moduły, ale linker ich nie dołącza; ich usunięcie z zależności nie było uzasadnione rozmiarem. Nie ucinano fontów używanych na ekranie, parserów modeli ani diagnostyki sprzętu. Pozostały dotychczasowe CRC z ROM, fonty warunkowe oraz zewnętrzny `europe.wxgeo`.

Koszt ustawień: tablica 7 bajtów, 2 pola migawek limitów zadania, maska redraw, flaga niezależnego testu UART i wyrównanie. Różnica statycznego RAM pomiędzy końcem IV a V.A to 24 B; nie dodano alokacji dynamicznej ani bufora klatek. Po zarezerwowaniu minimalnych 40 KiB pozostaje tylko 3344 B na dalszą rozbudowę; do preferowanych 48 KiB wciąż brakuje 4848 B.

### Testy hostowe i sprzętowe

- Host: test wszystkich wartości i zawijania opcji, izolacji pól, wartości domyślnych i wyboru okna historii; przeszły też testy osi radaru, siatki Burz i kompozycji etykiet. Sprawdzono rzeczywisty zestaw glifów `ui_14.vlw` i `ui_20.vlw`. U+00D7 nie występuje w foncie menu, dlatego etykieta używa `4x4`, `6x6`, `8x8`; pozostałe znaki użyte w menu mieszczą się w fontach.
- Sprzęt: jedyne wykryte fizyczne USB to `COM15`, CH340. Zweryfikowano dane partycji i wyboru slotu przed zapisami oraz hash aplikacji po zapisie do `0x10000`. Nie resetowano NVS, nie wgrywano LittleFS i nie korzystano z OTA. Uruchomienie potwierdziło ESP32-D0WD-V3, 4 MiB Flash, brak PSRAM. Drugiego egzemplarza nie testowano.
- Przed końcową korektą UART i glifu: log z rozruchu pokazał `activeCities=2` oraz po jednej próbie aktualnej, prognozy i AQI dla indeksów 0 i 1. RAD uruchomił tylko indeks 0, bieżące miasto. Nie aktywowano Tarnowskich Gór, żeby nie zmieniać ustawień NVS używanej stacji. To dowód dla zarejestrowanego cyklu, nie dla każdej kombinacji łączności.
- Zmiana wszystkich siedmiu opcji została potwierdzona przez UART. Użytkownik potwierdził przywrócenie domyślnych dotykiem i zauważył brakujący glif w siatce. Próba z włączonymi Burzami 6x6: 36/36 lokalizacji w 3 GET, TLS zweryfikowany; 10 452 ms pobrania, ~29,5 ms parsowania i 252 ms renderowania. Heap przed zadaniem 186 308 B, po TLS 126 232 B, po zamknięciu TLS przed zwróceniem stosu 170 984 B; minimum 106 416 B i najmniejszy zanotowany największy blok 63 476 B. Zapas stosu zadania przed partią min. 6968 B. To pojedynczy pomiar, nie pełny test wydajności.
- Końcowy obraz (RainViewer podczas testu) pokazał po UART wszystkie trzy poprawione etykiety, w tym `Siatka: 8x8 (4x4)`. Po wyłączeniu Burz i próbie odświeżenia log zawiera `disabled, no request`, podkład SD odrysowano w 253 ms, a Open-Meteo nie dostał żądania w tej sesji. Na starcie oba profile Wi-Fi początkowo zawiodły; po późniejszym połączeniu log pierwszego cyklu potwierdził pogodę, prognozę i AQI tylko dla indeksów 0 i 1 oraz RAD dla miasta 0. Nie jest to kontrolowany test fizycznej utraty Wi-Fi.
- Próba LibreWXR po tej korekcie: zweryfikowany TLS, manifest z 12 obserwacjami i 6 prognozami; podczas pobierania jedna treść zakończyła się błędem transportowym po ~16 s. Widok miał 0/6 zaakceptowanych kafelków w 56 099 ms, przy minimum heap 94 196 B. Zadanie historii wystartowało, nie zarejestrowano jego końca. Nie zaliczono testu kompletności obrazu ani sprzętowej weryfikacji limitu 3 klatek i prognozy ustawionej na 0. Brak dowodu resetu lub jednoznacznego powodu odrzucenia pozostałych kafelków.
- Do wykonania przed RC: dwa urządzenia, powtarzalne porównanie 2/3 miast, kompletna regresja obu slotów, sprawny dotyk z gestami, rzeczywiste przerwy łączności, 100 odtworzeń każdej nowej warstwy i test 24–72 h. Żaden z tych testów nie jest tu oznaczony jako zaliczony.

### Walidacja i kolejność prac

- Motyw grafitowy w V.A: ląd `#303731`, woda `#243D46`, granice `#8C9383` i linia brzegowa `#547176` po konwersji do RGB565. LibreWXR używa palety 12 (33/40 Max Storm) i pasującej legendy; RainViewer pozostaje przy Universal Blue (2), a Chmury przy `clouds_new`. Kafelki obu palet mają rozłączne klucze cache. Dodanie motywu oraz legendy po poprawkach gestów i stopki kosztowało 176 B obrazu, bez wzrostu statycznego RAM. Podgląd kolorów był weryfikowany na komputerze; czytelność słabych ech na LCD w nocy pozostaje do sprawdzenia. Tego obrazu nie wgrywano.

- [Budżet API](WEATHER_MAPS_API_BUDGET.md) rozdziela prognozy tekstowe, mapy, pozostałe serwisy oraz narzut błędów i cache. Ścieżki map nie pogorszyły TLS; dotychczasowa pogoda/WAQI/RAD wymaga osobnego utwardzenia przed wydaniem.
- Niezmienione: współdzielenie kolejki/rasteru, kompozycja znaczników w wierszach, rozdzielenie faz TLS i PNG. [Raport etapu IV](WEATHER_MAPS_STAGE4_THUNDERSTORMS.md) dokumentuje wcześniejszy test ETag/304; publiczne `generated` nie jest wydaniem prognozy. Mechanizm zatrzymania pobierania historii z zachowaniem już gotowych klatek i ewentualny cache ETag to prace V.D, nie funkcje V.A.
- V.B / V.C / V.D: nie rozpoczęto. Nie wystawiono aktywnych opcji historii/prognozy Chmur ani rozszerzonego odtwarzacza Burz. Przed kolejnym etapem ocenić wyniki seryjne, zapas pamięci i wprowadzać rozszerzenia w osobnym środowisku testowym.
- Instalacja testowa: FAT32, istniejący pakiet `europe.wxgeo` i katalog cache zgodnie z [raportem I.B](WEATHER_MAPS_STAGE1_OPTIMIZATION.md); przed USB sprawdzić rzeczywiste partycje i wybór aktywnego slotu, zapisywać tylko obraz aplikacji. Zachować obraz poprzedniej aplikacji do powrotu przez USB. Nie uruchamiać `uploadfs`, nie kasować pamięci ani nie publikować przez OTA. Docelowy RC i testy aktualizacji obu slotów zostają na V.D.

Zmienione obszary: `platformio.ini`, `main.cpp`, `weather_maps*.{h,cpp}`, `weather_map_settings.h`, `weather_tile_cache.cpp`, cztery serwisy pogody/AQI/RAD (parser i/lub identyfikacja prób), skrypt rejestracji UART i raport API.
