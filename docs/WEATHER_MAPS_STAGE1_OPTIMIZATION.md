# Mapy pogodowe, etap I.B

## Rozmiar i pamięć

Pomiary z `firmware.bin` (uwzględniają nagłówki i wyrównanie obrazu). Slot pozostaje bez zmian: 1 310 720 B. `size` podaje sekcje ELF i nie zastępuje pomiaru BIN.

| Wariant | BIN [B] | Wolne [B] | Zmiana [B] |
|---|---:|---:|---:|
| Etap I.A, referencja z podstawowymi gestami pogody | 1 302 288 | 8 432 | — |
| Przeniesienie benchmarków, jednobajtowa tablica CRC | 1 290 048 | 20 672 | −12 240 |
| Geometria poza Flash, pozycje stacji liczone offline | 1 268 880 | 41 840 | −21 168 |
| Wspólna maszyna gestów i pinch | 1 269 280 | 41 440 | +400 |
| CRC z ROM, pełniejsze etykiety, obsługa statusu HTTPS | 1 268 688 | 42 032 | −592 |
| Wariant z logiem źródła geometrii | 1 268 736 | 41 984 | +48 |
| Wariant końcowy: stopka raz na klatkę i polskie nazwy stacji z generatora | 1 268 752 | 41 968 | +16 |
| Wariant benchmarkowy użyty do serii 100 odrysowań | 1 288 848 | 21 872 | — |
| Standardowa stacja, bez funkcjonalności map | 1 199 168 | 111 552 | — |

Po dodaniu samych gestów statyczny RAM zmalał z 80 964 do 80 956 B. `g_touchGesture` zajmuje 24 B, zastępuje poprzedni stan nawigacji; struktura punktów GT911 jest mniejsza. Gesty nie alokują heap ani bufora bitmapy. Geometria ma niezależny koszt: do 13 590 B heap dla dostarczonego pakietu, tylko na czas rysowania. Zwolnienie poprzedza rozpoczęcie TLS. Wczytanie i wybór odcinków są wykonywane na nowo po powrocie z pobierania.

Analiza referencji: Xtensa `nm -S -C --size-sort --radix=d`, `size -A`, `objdump -h` i `tools/analyze_weather_maps_size.py <ścieżka-do-firmware.map>`. Poniższe sumy dotyczą załadowanych sekcji, bez BSS, debug, wyrównania i wpisów odrzuconych przez linker. Składniki już obecne w zwykłej stacji nie są przyrostem spowodowanym przez mapy.

| Składnik referencyjny | Załadowane bajty |
|---|---:|
| `main.cpp.o`, największy obiekt aplikacji | 57 323 |
| TFT_eSPI / mDNS / LittleFS (`lfs.c.obj`) | 37 300 / 23 781 / 19 763 |
| `weather_maps.cpp.o` / `weather_maps_fetch.cpp.o` / `weather_tile_cache.cpp.o` | 27 134 / 9 598 / 4 795 |
| PNGdec z zlib | 23 350 |
| Kod Arduino SD + FatFS | 8 101 + 19 216 |
| WiFiClientSecure / mbedTLS / mbedCrypto / mbedX509 | 8 186 / 44 639 / 102 712 / 8 573 |
| Łańcuch CA map (`MAP_DIAG_ROOT_CA`) | 1 941 |
| Odcinki Natural Earth (`BASE_LINES`) | 13 590 |
| Font map: metryki + bitmapy | 990 + 2 097 |

Największe symbole referencyjne: `BASE_LINES` 13 590 B, `_vfprintf_r` 12 258 B, `_svfprintf_r` 11 979 B, `__ssvfscanf_r` 9 345 B, zlib `crc_table` 8 192 B. `baseCities` 11 944 B jest BSS, nie obrazem Flash. Wywołania projekcji Web Mercator dociągały m.in. `__kernel_rem_pio2`, `__ieee754_rem_pio2`, `__kernel_tan` i `log1p`. Dekoder PNG używa teraz CRC32 ESP32 ROM, bez wyłączania weryfikacji. Nie usuwano funkcji zwykłej stacji ani nie zastępowano używanych wariantów `printf` i `scanf` niezgodnymi zamiennikami.

Wersja końcowa I.B z mapami jest o 69 584 B większa od standardowego firmware. W porównaniu przed ostatnią korektą etykiet i stopki moduły `weather_maps.cpp.o`, `weather_maps_fetch.cpp.o`, `weather_tile_cache.cpp.o` zajmowały odpowiednio 13 342, 8 775 i 3 240 B. PNGdec zajmuje 14 278 B; w obrazie nie ma tablicy zlib `crc_table`. Sterownik SD i FatFS pozostają kosztami 8 101 i 19 216 B; standardowy wariant ma 1 419 B z `libSD.a` i nie linkuje sekcji FatFS używanych przez mapy. Różnica wariantu benchmarkowego użytego w próbie 100 względem odpowiadającego mu wariantu funkcjonalnego to 20 112 B, z czego 13 590 B stanowi zapasowy podkład we Flash.

## Zasoby i lokalizacja

`tools/generate_weather_base.py` generuje [pakiet `europe.wxgeo`](../assets/weather_maps/europe.wxgeo) i tabelę niewielkiej liczby polskich etykiet. Punkty miast pochodzą z Natural Earth v5.1.2 1:10m, granice i jeziora pozostają w poprzednich skalach. W runtime nie ma słownika tłumaczeń. Nazwy takie jak Rauen nie są zmieniane. Podpisy mają priorytet dla stacji; podpis pobliskiego miasta może trafić na lewą stronę punktu, aby uniknąć kolizji.

Firmware szuka `maps/europe.wxgeo` na LittleFS i microSD, w tej kolejności. Aktualizacja to wymiana jednego pliku; nie wymaga `uploadfs`. Pakiet `WXG1`, little-endian: 4 B magic, 2 B wersja formatu, 1 B zoom źródła, 1 B rozmiar rekordu, 4 B liczba odcinków, 4 B rewizja danych i 4 B CRC32 payloadu. Rekord 10 B: `x1,y1,x2,y2` (po 2 B), styl i zarezerwowany bajt. Loader sprawdza długość, zakres i CRC. Bez pasującego pakietu zwykła stacja działa, a mapa zachowuje etykiety i dostępne kafelki, wyświetlając „Brak podkładu mapy”. Font pozostaje w Flash: 3 087 B to niewielki koszt względem ryzyka powrotu do błędów czytania glifów z FS.

`weather-maps-stage1-bench` zachowuje referencyjną geometrię wbudowaną jako fallback i polecenia UART: `p` tworzy pakiet na SD bez nadpisywania, `o` symuluje brak sieci dla map, `n` wykonuje 100 pełnych odrysowań aktualnego widoku wyłącznie z cache, `t` sprawdza 100 lokalnych dekodowań PNG, `v` testuje SD, `k` porównuje połączenia TLS. Funkcjonalne środowisko `weather-maps-stage1` nie zawiera benchmarków.

## Pomiary sprzętowe i testy

ESP32-D0WD-V3 v3.1, COM15/115200, karta w slocie. Wyłącznie lokalny port, bez aktualizacji OTA, kasowania NVS, zmiany partycji ani uploadu LittleFS. Logi: `logs/weather_maps_stage1.log` (I.A) i `logs/weather_maps_stage1b.log` (I.B).

W oprogramowaniu referencyjnym I.A Radar Kielce: 6/6, 30 304 ms pobrania, 921 ms renderowania, 103 ms transferu kafelków do TFT; potwierdzony obraz LCD. Chmury Kielce: 6/6 z HTTPS (26 312 ms) i 6/6 z SD (538 ms przygotowania bez HTTPS), renderowanie 1 281–1 282 ms. Użytkownik potwierdził obraz Chmur dla Kielc i Rauen na LCD. Starszy firmware nadal miał ograniczoną liczbę miast i „Warsaw”; tych obserwacji nie zaliczamy jako sprawdzenia lokalizacji I.B.

W oprogramowaniu benchmarkowym I.B na COM15:

- Polecenie `p` utworzyło pakiet 13 610 B na karcie. Loader odczytał go z SD i dla `Z6` Kielce przyciął 1 359 odcinków do 48. W przykładowym przebiegu odczyt z weryfikacją i przydziałem pamięci trwał 24 271 µs, a przygotowanie 507 µs.
- Radar z SD: **100/100 pełnych klatek, każda 6/6**, bez TLS i bez restartu/WDT w logu. Rysowanie 688–694 ms (średnio 690,86 ms). Licznik plików PNG po każdej klatce wynosił 0. Po zwolnieniu zasobów wolny heap 173 856–174 384 B; najmniejszy odczyt minimum 91 112 B. Największy wolny blok po zwolnieniu zawsze 94 196 B.
- Chmury Kielce z HTTPS → SD → PNG → LCD: 6/6, 23 980 ms pobrania, 1 049 ms renderowania, w tym 86 896 µs transferu kafelków do TFT. Jedno TLS (7 821 ms TCP+TLS, certyfikat zweryfikowany), pięć ponownych użyć. W renderze: otwarcie PNG 63 107 µs, odczyt 283 939 µs, podkład wierszy 22 900 µs, alfa 25 316 µs i podpisy 10 731 µs. Po zwolnieniu pamięci wolne 173 576 B, największy blok 94 196 B. Rozmiary odpowiedzi PNG były identyczne jak w przebiegu Chmur I.A.
- Test SD po TLS: 64/64 bloków zapisu i odczytu po 4 KiB, integralność PASS. Zapis 381 KiB/s, odczyt 858 KiB/s. W tym samym przebiegu mapy czas funkcji zapisu porcji SD i czas odbioru ciała HTTP nakładają się, ponieważ dane są zapisywane podczas odbierania.
- Ponowne lokalne dekodowanie wzorców alfa: 100/100, 3 053 ms. Sterowanie tylko UART: Rauen Z6 → Z7 → przesunięcie → centrowanie → Kielce Z6. Podkład za każdym razem pochodził z SD, 255–265 ms na odrysowanie; nie wysyłano w tej serii żądań po nowe kafelki.

Po wgraniu wariantu końcowego przez USB, bez aktualizacji stopki po każdym kafelku: Radar Kielce 6/6 z SD, **481 ms** renderowania, 72 991 µs transferu TFT. Odczyt i przygotowanie podkładu poprzedzały pomiar renderowania (23 493 + 512 µs). Manifest RainViewer przekroczył limit negocjacji TLS (16 084 ms); stacja narysowała ważną klatkę z cache. To rzeczywista próba działania bez odpowiedzi serwera, nie fizyczne odłączenie Wi-Fi. Nie jest to dowód, że każda klatka Chmur zmieści się w 500 ms.

Pomiar Keep-Alive 10 618 ms obejmował sześć odpowiedzi z hosta kafelków, jedno połączenie TLS i weryfikację, bez zapisu plików docelowych. Pełne odświeżanie Radaru obejmowało osobne połączenie manifestu, drugie dla kafelków (łącznie 19 388 ms TCP+TLS w zaliczonym przebiegu), 5 960 ms odbioru ciał kafelków, SD, sprawdzanie CRC i pozostałe opóźnienia. Czasy odpowiedzi i rozmiary kafelków nie były identyczne. Wariant bez Keep-Alive miał sześć połączeń i 58 427 ms. Nie logujemy tokenów ani autoryzowanych URL-i.

Geometria jest rzutowana i przycinana raz na przebieg rysowania, zamiast przeliczać całą tablicę w każdym wierszu. Benchmark mierzy przygotowanie geometrii, otwarcie i odczyt PNG, obliczanie podkładu wiersza, alfa, etykiety i transfer do TFT. `tileDecodeDrawUs` zawiera etapy zależne od siebie (np. `open` zawiera pierwsze odczyty); nie wolno sumować wszystkich liczb wprost. Cache podkładu RGB565 wymagałby 184 320 B na widok i około 246 ms samego sekwencyjnego odczytu przy wcześniejszym pomiarze 731 KiB/s. Nie wdrożono go bez porównania na płycie. Gdyby był testowany, klucz musi obejmować `x,y,z`, wymiary, rewizję danych, styl i kolory, a transfer przebiegać w niewielkich pasach.

Testy na PC: `tests/touch_gesture_test.cpp` sprawdzają tap, hold bez drugiej akcji, oba kierunki i drag, pinch w obie strony, histerezę, zmianę kolejności ID, anulowanie dragu przez drugi palec, kolejność zwolnień, przekroczoną liczbę punktów i utratę komunikacji. Sprawdzają też klasyfikację odpowiedzi HTTP 401/403/429; to nie jest test odpowiedzi prawdziwego dostawcy. GT911 zachowuje odczyty `Wire` w porcjach po 32 B i odrzucanie niekompletnych ramek. Nie zaliczamy testu fizycznego dotyku na uszkodzonym panelu.

## Animacja i nierozwiązane kwestie

Po zakończeniu pomiarów sensowna jest kolejka po 12–13 klatek tylko wtedy, gdy dostawca faktycznie zwraca taką historię. Ten sam podkład i klucze `warstwa, czas, zoom, x, y, styl`; pobieranie przyrostowe bez równoległego dekodera, posiadanie najwyżej bieżącego dekodera i pasma RGB565. Dla 13 klatek 320×288 pełne przeliczone klatki zajęłyby 2 396 160 B na SD. To szacunek, nie pomiar. Rozważyć najszybsze odtwarzanie z pasów, prędkość regulowaną dopiero po ustaleniu kosztu każdego odczytu i rysowania. Nowcast LibreWXR, pojemność i retencja zależą od danych i warunków dostawcy; cache nie jest archiwum.

Nie wdrożono animacji ani warstwy burz. Testy sprzętowe prowadzono tylko przez UART. Otwarte: testy na sprawnym panelu i z opcjonalnym trzecim miastem, pełna weryfikacja odpowiedzi 401/403/429 dostawcy (bez umyślnego przekraczania limitów), próba fizycznej utraty Wi-Fi oraz powtarzalność czasu renderowania Chmur na wersji końcowej. Przed animacją warto jeszcze zmierzyć odczyt przygotowanych pasów SD/TFT i odzyskać dodatkowy zapas; 64 KiB jest nadal celem, nie wynikiem.

Pliki I.B: `platformio.ini`, `src/main.cpp`, `src/gt911.*`, `src/touch_gesture.*`, `src/weather_maps.*`, `src/weather_maps_fetch.*`, `src/weather_tile_cache.*`, `src/weather_map_http_policy.h`, `src/weather_base_data.h`, `tools/generate_weather_base.py`, `tools/analyze_weather_maps_size.py`, `tools/record_map_diag_uart.ps1`, `tests/touch_gesture_test.cpp`, `assets/weather_maps/europe.wxgeo`.
