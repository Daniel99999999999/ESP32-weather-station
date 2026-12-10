# Mapy pogodowe, etap I

Wersja I.B i aktualne pomiary są opisane w [raporcie optymalizacji](WEATHER_MAPS_STAGE1_OPTIMIZATION.md). Wersja funkcjonalna I.B czyta pełną geometrię z `maps/europe.wxgeo` na SD lub LittleFS; wyniki i architektura w dalszej części tego dokumentu opisują etap I.A.

`weather-maps-stage1` jest środowiskiem eksperymentalnym, poza `default_envs`. Firmware standardowy nie zawiera renderera, cache map ani PNGdec. Nie zmieniono partycji, orientacji LCD ani sprzętu. Tarnowskie Góry są domyślnie wyłączone, jeśli klucza `third_city` nie ma jeszcze w NVS. Istniejące ustawienie nadal obowiązuje.

## Uruchomienie na płycie

```powershell
pio run -e weather-maps-stage1 -j 2
```

Na badanej sztuce użyj COM15, UART 115200. Nie wykonuj `uploadfs` ani `erase`. Żeby nie zapisywać również tablicy partycji/metadanych OTA, zweryfikuj najpierw układ i aktywny slot przez odczyt, potem wgraj **tylko** `firmware.bin` na offset tego slotu. Na dotychczas testowanej sztuce porównano tablicę z `partitions.bin` i metadane z `boot_app0.bin` (`app0`, `0x10000`). Nie zakładaj tej wartości dla innego urządzenia lub po wydaniu OTA.

Rejestrator `tools/record_map_diag_uart.ps1 -Test stage1 -Port COM15` zapisuje pełne odebrane bajty do `logs/weather_maps_stage1.log`. Można użyć innego monitora zamiast rejestratora, ale nie otwierać portu w dwóch programach naraz. Komendy w monitorze wysyła się pojedynczo, bez konieczności naciskania edytora dotykowego:

| Klawisz | Działanie |
|---|---|
| `m` | Otwórz Mapy, tryb UART omija odpytywanie panelu na tym ekranie |
| `c` / `r` / `b` | Chmury / radar / zakładka burz w przygotowaniu |
| `+` / `-`, `w` / `a` / `s` / `d` | Zoom 5–7 i przesuwanie podkładu |
| `g`, `1` / `2` / `3` | Centrowanie, wybór dostępnego miasta |
| `f`, `x` | Odśwież brakujące dane, powrót do pogody miasta wybranego na mapie |
| `l` | W trybie UART przełącza podgląd samego podkładu, bez pobierania kafelków. `ml` w jednej paczce otwiera od razu taki podgląd. |
| `k` | Benchmark 6 kafelków RainViewer z i bez utrzymywania połączenia, najwyżej raz na minutę |
| `t` | 100 lokalnych cykli odczytu, walidacji i dekodowania PNG tRNS 1- i 2-bit |
| `v` | Benchmark microSD, 256 KiB na plik testowy, rzeczywisty bufor tylko 4 KiB |

Benchmarki uruchamiaj po zakończeniu bieżącego pobrania i renderowania.

Na ekranie pogody przesuń palec w lewo, by przejść do następnego aktywnego miasta, albo w prawo, by przejść do poprzedniego. Lista jest zapętlona i pomija wyłączone miasto. Krótkie stuknięcie poza przyciskiem Noc/Auto otwiera mapę wybranego miasta. Długie przytrzymanie nadal otwiera menu. Przy mocno przygaszonym LCD pierwszy gest nawigacji tylko go wybudza.

Na mapie przeciągnięcie w obszarze podkładu przesuwa mapę, a przycisk **Wróć** otwiera pogodę miasta wybranego na mapie. Etap I.B dodaje też dyskretne powiększanie dwoma palcami; logika jest sprawdzona syntetycznie, nie na niesprawnym panelu. Komendy `k`, `t`, `v` i dodatkowe narzędzia pomiarowe są dostępne w osobnym środowisku `weather-maps-stage1-bench`.

## Architektura i źródła

- `weather_tile_cache.*`: wyłącznie `/WXMAPS1` na microSD. Klucz identyfikuje dostawcę, warstwę, klatkę, z/x/y, paletę i styl. Własny plik `.part` jest publikowany przez zmianę nazwy po sprawdzeniu nagłówka, struktury i CRC PNG, rozmiaru oraz `fsync()`. FAT nie jest systemem transakcyjnym: po utracie zasilania czytelnik odrzuca uszkodzone wpisy, następne uruchomienie usuwa pozostałe własne `.part`. Pliki spoza tego katalogu i nierozpoznane nazwy nie są sprzątane. Limit domyślny 32 MiB, flaga `WEATHER_MAP_CACHE_MIB=1..64`.
- `weather_maps_fetch.*`: osobne zadanie FreeRTOS. Najpierw aktualna klatka, środek viewportu przed sąsiadami. Nie pobiera ponownie poprawnych kafelków o tym samym kluczu. Zasoby HTTPS z weryfikacją CA i nazwą hosta są zamykane przed przekazaniem renderu. Próbuje ponownie wykorzystać połączenie wyłącznie w obrębie jednego hosta. Bez SD pokazuje najwyżej jeden kafelek z RAM przy wystarczającej pamięci, w innym przypadku sam podkład. Automatyczne okresowe pobieranie animacji nie jest włączone.
- `weather_maps.*`, `weather_base_data.h`, `tools/generate_weather_base.py`: 320 × 288 widoku w ekranie 320 × 480. Lokalny [Natural Earth v5.1.2](https://github.com/nvkelso/natural-earth-vector/tree/v5.1.2/geojson), generalizowane granice/linie brzegowe 1:110m i jeziora 1:50m, miasta i marker stacji. [Domena publiczna](https://www.naturalearthdata.com/about/terms-of-use/). Wektory zapisane w pikselach Web Mercator z=7. Renderer odtwarza podkład dla każdego wiersza i składa alfa w RGB565; nie czyta GRAM i nie rezerwuje pełnej klatki.
- [RainViewer Weather Maps API](https://www.rainviewer.com/api/weather-maps-api.html): osobisty/edukacyjny użytek, atrybucja na ekranie, obserwacje bez nowcast, zoom maks. 7, ograniczone odpytywanie manifestu, przerwanie serii po HTTP 429. Zachowanie maksymalnie okna dwóch godzin, może być krótsze zależnie od odpowiedzi. Czas na ekranie to czas **klatki**, nie pojedynczych obserwacji stacji radarowych.
- [OpenWeather `clouds_new`](https://openweathermap.org/api/weathermaps), zgodnie z [licencją konta i atrybucją](https://openweathermap.org/guide#licensing-and-attribution). Cache jest lokalny, nie jest publikowany. Limit retencji do końca 15-minutowego okna pobierania, skracany według `Cache-Control`/`Age`; `no-store`, `no-cache` i `private` wyłączają zapis. Czas na ekranie identyfikuje **okno pobrania**, nie czas obserwacji, którego ten endpoint nie podaje. Nie publikuj cache ani klucza API.

Klucz cache rozróżnia czas i styl klatki, a widok nie pobiera tych samych zasobów przy ponownym renderze. Nie ma jeszcze odtwarzacza, pobierania historii ani mapy ostrzeżeń burzowych.

## Weryfikacja

Wyniki poniżej należy odróżniać od wcześniejszego benchmarku pojedynczego kafelka opisanego w [raporcie sprzętowym](WEATHER_MAPS_HARDWARE_TESTS.md).

| Obraz | `firmware.bin` | Zapas w slocie 1 310 720 B |
|---|---:|---:|
| Standardowy build porównawczy bez map, przed poprawką GT911 | 1 198 064 B | 112 656 B |
| Standardowy build bez map z poprawką GT911 | 1 198 176 B | 112 544 B |
| Etap I, standardowe flagi, przed poprawką GT911 | 1 296 688 B | 14 032 B |
| Etap I z poprawką GT911, standardowe flagi | 1 296 816 B | 13 904 B |
| Etap I z diagnostyką TCP/TLS i SD | 1 297 968 B | 12 752 B |
| Etap I z fontem map z Flash i podkładem rysowanym od razu | 1 301 952 B | 8 768 B |

Obraz map mieści się w istniejącym slocie, ale **nie osiąga celu 40 KiB zapasu**. Próba optymalizacji podczas linkowania nie zmniejszyła obrazu i została wycofana.

Na badanej sztuce rozruch przerywał `TG1WDT_SYS_RESET` po komunikacie o zamontowaniu LittleFS, przed uruchomieniem Wi-Fi i przed wejściem na mapy. Taki sam objaw wystąpił w eksperymencie i w buildzie kontrolnym bez map oraz po odłączeniu zasilania w eksperymencie. Wspólny sterownik GT911 miał dwa niezależne błędy: odczyt 185 B bez sprawdzenia limitu bufora `Wire` (128 B w używanym Arduino-ESP32) i brak walidacji liczby punktów. Z poprawką stacja przeszła rozruch i działała co najmniej 300 s w pierwszym zarejestrowanym pomiarze. Karta cały czas pozostawała w slocie. Nie jest to jeszcze test długotrwały ani test sprawnego dotyku. Surowe przebiegi w `logs/weather_maps_stage1.log`.

Pierwszy przebieg po poprawce GT911:

- 100/100 lokalnych cykli PNG tRNS 1- i 2-bit w 3 061 ms. Po każdym cyklu zwalniano dekoder. Wolny heap 163 660 B i największy blok 94 196 B przed oraz po serii, identyczne również we wszystkich pięciu próbkach pośrednich. Test nie obejmuje 100 cykli zapisu na SD i TLS.
- Widoki Chmury i Radar pokazały podkład bez nakładki. Przekazanie do renderera zajęło odpowiednio 1 i 4 ms, rysowanie podkładu ok. 310 ms. Poprzedniego 13-sekundowego oczekiwania nie odtworzono; w normalnym widoku w tym samym przebiegu blokujące etapy pogody trwały do 2,7 s na render i 2,4 s na sieć.
- TCP + TLS kończyło się kodem błędu przed HTTP, po 10,6–11,7 s. Próby SD z rzeczywistym buforem 4 KiB nie potwierdziły integralności. Wstępnych wartości szybkości z niepełnych odczytów nie traktujemy jako pomiaru wydajności. Brak jeszcze zaliczenia pełnego viewportu.

W osobnym przebiegu, przed pierwszym połączeniem HTTPS map, rzeczywisty bufor SD 4 KiB zaliczył wszystkie 64 bloki zapisu i odczytu (351 i 731 KiB/s). Test po nieudanych połączeniach TLS nadal wymaga potwierdzenia po poprawkach.

Na zdjęciach przy niezmienionych obrysach napisy zamieniały się w paski po kolejnych operacjach. Po resecie i wejściu w zakładkę Burze przed testem HTTPS napisy były czytelne. Nowa ścieżka napisów map korzysta z 2-bitowych glifów tej samej czcionki, zapisanych w pamięci programu, bez uchwytu LittleFS (`tools/generate_weather_map_font.py`). Podkład rozpoczyna pracę przed fazą sieciową, domyślnie od `Z6`; w poprzednim `Z7` okolice Kielc mieściły zaledwie jeden odcinek użytych geometrii. W trybie lokalnym na COM15 podkład narysował się w 324 ms. Użytkownik potwierdził zdjęciem widoczne granice, położenie Kielc i czytelne napisy z polskimi znakami. Brak danych kafelków i artefakty tekstowe to odrębne wyniki testu.

### Pełna klatka Radaru na LCD (COM15, 2026-12-08)

- Po uruchomieniu stacja narysowała 5/6 kafelków z cache microSD. Po odświeżeniu pobrała od RainViewer i narysowała **6/6 kafelków** (`Z6`, Kielce). HTTPS zamknięto przed alokacją dekodera PNG.
- Przy pełnym odświeżeniu pobieranie zajęło 30 304 ms, przekazanie do renderera 9 ms, a renderowanie klatki 921 ms, w tym 103 ms transferu kafelków do TFT. Minimum wolnego heap w tym przebiegu wyniosło 83 384 B. Największy wolny blok miał 94 196 B przed alokacją dekodera i po zwolnieniu buforów (47 092 B przy zaalokowanym dekoderze).
- Użytkownik potwierdził na fizycznym LCD widoczną warstwę opadów, czytelne podpisy i status `SD 6/6`. Smużenie widoczne na zdjęciu pochodziło z aparatu. Surowy pomiar: `logs/weather_maps_stage1.log`.

W osobnym wcześniejszym pomiarze sześć kafelków RainViewer pobrano w 10 618 ms przez jedno połączenie TLS z Keep-Alive, a bez niego w 58 427 ms przez sześć połączeń. Test pełnego widoku warstwy Chmury pozostaje otwarty.
