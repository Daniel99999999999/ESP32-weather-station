# Mapy pogodowe, etap III: LibreWXR i nowcast

## Zakres

RainViewer pozostaje domyślny. Na karcie Radar obok odświeżania znajduje się przycisk z aktywnym dostawcą; dotknięcie zapisuje wybór w oddzielnym kluczu NVS `radarSrcV1`. W trybie UART `e` przełącza dostawcę tylko do restartu, a `E` przełącza i zapisuje wybór. Zmiana anuluje pracę poprzedniego widoku bez czekania na rysowanie i zeruje kolejkę. Nowy worker może zacząć dopiero po zamknięciu poprzedniego połączenia i oddaniu zasobów przez poprzednie zadanie. Awaria zapisu NVS jest logowana, nie blokuje zmiany w RAM.

Strzałki klatek są trójkątami TFT (poprzednich glifów nie było w tablicy). Domyślne tempo to 750 ms; dostępne są 500 i 1000 ms. Nazwy i znaczniki miast nadal trafiają na TFT razem z wierszem RGB565. Nie dodano bufora całej klatki ani Open-Meteo. Wariant standardowy nie włącza kodu map. Zapis testowy przez USB ograniczono do `app0`; bez modyfikacji partycji, kasowania NVS, uploadfs ani OTA.

## Kontrakt publicznego API

[Manifest publiczny](https://api.librewxr.net/public/weather-maps.json) odczytany na komputerze 9 grudnia 2026: 12 obserwacji, 6 klatek prognozy. Dane korzystają z opisanego w [kontrakcie API](https://github.com/JoshuaKimsey/LibreWXR/blob/main/docs/web-integration-guide.md) formatu XYZ. Dwa testowe kafelki dla Kielc i Rauen: HTTP 200, indeksowane PNG 256 × 256, 4 bity na indeks, odpowiednio 3 992 i 13 967 B; poprawny `X-Frame-Timestamp` i `Cache-Control: public, max-age=300`. Obszar obejmuje m.in. europejski [kompozyt OPERA](https://librewxr.net/docs/doc-viewer?doc=coverage); serwis stosuje także dane zastępcze, m.in. globalne obserwacje satelitarne NOAA RRQPE i w prognozie modele numeryczne. Kod renderuje produkt LibreWXR, nie przypisuje źródła instrumentalnego do konkretnego piksela bez metadanych.

Manifest i kafelki LibreWXR mogą pochodzić wyłącznie z `api.librewxr.net`; niezaufany host lub ścieżka, przekierowanie i niezgodny znacznik klatki nie są przyjmowane. Rzeczywisty łańcuch z komputera: certyfikat serwera → Let's Encrypt YE1 → ISRG Root YE → ISRG Root X2 (podpisany przez X1). ESP32 zweryfikował go dotychczasowym ISRG Root X1. Nie dodano certyfikatu liścia ani trybu insecure. Hostowo potwierdzono poprawne odpowiedzi dla obu miast; HTTP 200 może oznaczać także przezroczysty obszar bez opadu, a nie uszkodzenie.

[Warunki publicznej instancji](https://librewxr.net/terms.html) pozwalają na interaktywne użycie i cache, nie zapewniają SLA i zabraniają masowego pobierania lub obchodzenia limitów. Lokalny test odtwarza z SD, nie odpytuje hosta dla każdego odrysowania. Wspólny limit cache to 32 MiB i krótsza z retencji aplikacji oraz żywotności HTTP (w tym `Age`). HTTP 429 wstrzymuje żądania oddzielnie dla każdego dostawcy. Nie tworzymy archiwum klatek. Użyto wspólnej palety Universal Blue (2), w zakresie zoomu 5–7 wspólnym z lokalnym podkładem.

Atrybucja: **LibreWXR (librewxr.net)**, dane [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); lokalne granice i nazwy: Natural Earth (NE). Europejskie obserwacje i wypełnienia: EUMETNET OPERA, NOAA/NESDIS RRQPE, Radar-DPC (włoskie dane DPC pod [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/)); prognoza może korzystać także z DMI HARMONIE-AROME DINI, DWD ICON-EU i ECMWF IFS. Dla całego produktu i innych obszarów obowiązuje [aktualny wykaz źródeł i ich atrybucji](https://github.com/JoshuaKimsey/LibreWXR#data-sources). Rozpowszechnianie pochodnych włoskich kafelków wymaga zachowania CC BY-SA. Dostawcy nie patronują aplikacji.

## Prognoza i cache

`radar.past` oraz `radar.nowcast` są parsowane osobno. Najpierw udostępniana jest najnowsza kompletna obserwacja, a na polecenie użytkownika kolejka pobiera brakujące kafelki historii, następnie prognozę. Ograniczenia RAM: do 13 obserwacji i do 8 najbliższych prognoz, lecz faktyczna liczba i zakres są odczytywane z manifestu. Brak prognozy nie wyłącza historii. Do kolejki trafia wyłącznie kompletny, ważny widok. Wszystkie czasy są przechowywane jako epoch, a LCD używa czasu lokalnego.

Publiczny nowcast publikuje czas ważności, nie czas wydania. Według [implementacji serwera](https://github.com/JoshuaKimsey/LibreWXR/blob/main/src/librewxr/api/routes.py) `generated` jest czasem odpowiedzi, a podczas regeneracji kolekcja prognoz może być jeszcze zakotwiczona w poprzednim cyklu. Zatem `Prog. +30 min od obs.` oznacza różnicę względem najnowszej obserwacji z tego manifestu, **nie** deklarowany czas wyprzedzenia od wydania. Dokładny czas wydania pozostaje nieznany. Kafelek prognozy ma w kluczu klasę i identyfikator migawki `generated`, więc nowsza migawka nie przejmuje pliku tylko na podstawie takiego samego czasu ważności. HTTP Cache-Control jest nadal respektowane, także przez CDN. Migawki o cofniętym czasie nie wprowadzają prognozy.

Klucz cache zawiera dostawcę, rodzaj klatki, czas i parametry kafelka. Prefiksy to `R-R` (RainViewer), `L-R` (LibreWXR: obserwacje), `F-R` plus numer migawki (LibreWXR: prognoza), `O-C` (Chmury). Są to klucze w tym samym cache SD, nie osobne systemy. Przełączenie dostawcy nie usuwa nadal ważnych danych drugiego. Oś czasu używa niebieskiego dla obserwacji, pomarańczowego dla prognozy i białych znaczników granicy oraz pozycji. Godzina prognozy jest podpisana „Ważna”, nie „Obserw.”.

## Pierwsze pomiary urządzenia

ESP32-D0WD-V3 v3.1, COM15 / 115200, microSD, zoom 6. Wariant z obserwacjami LibreWXR narysował Kielce 6/6: pobranie 22 145 ms, rysowanie 348 ms. TLS manifestu 4 847 ms (DNS 39 ms), drugi TLS dla kafelków 4 882 ms. Dwa limity transportu w pierwszym zbieraniu historii zostawiły 2/12 kompletnych klatek (35 540 ms; 6 trafień cache, 11 pobranych kafelków); log rozróżnia niepełny widok od wyczerpania budżetu transportowego.

Rauen: 6/6, przygotowanie 21 602 ms, rysowanie 483 ms. Manifest bez nowej obserwacji; 4 pobrane kafelki, 2 już współdzielone w tym samym dostawcy i zoomie z widokiem Kielc. Przy uruchomionym TLS próbka okresowa: wolny heap 100 584 B, największy blok 51 188 B; raport po zamknięciu TLS: 153 380 B wolne, największy blok 94 196 B. To obserwacje w konkretnym momencie, nie dokładny szczyt alokacji wewnątrz negocjacji.

| Seria z microSD | Klatki / unikatowe | Render śr. / min / max / mediana / p95 [ms] | Śr. odstęp / FPS | SD / PNG / alfa / TFT [ms] |
|---|---:|---:|---:|---:|
| Kielce, 750 ms, obserwacje | 111 / 2 | 394,05 / 381 / 432 / 405 / 406 | 756,15 ms / 1,322 | 24,03 / 33,51 / 22,38 / 71,75 |
| Kielce, końcowy build, 750 ms, obserwacje | 107 / 2 | 458,23 / 443 / 500 / 469 / 472 | 754,72 ms / 1,325 | 25,06 / 42,58 / 20,79 / 86,65 |
| Kielce, końcowy build, 750 ms, obserwacje i prognoza | 39 / 10 | 502,72 / 436 / 571 / 511 / 544 | 754,39 ms / 1,326 | 20,77 / 41,76 / 20,52 / 86,55 |

Pełna pętla średnio 1 512,37 ms. Minimum wolnego heap od startu 86 116 B, najmniejszy z zaobserwowanych największych bloków podczas dekodowania 47 092 B, pliki PNG 0 po klatce / 1 maksymalnie. Bez dalszych żądań w serii, resetów ani WDT. Seria odtwarza dwie różne klatki, nie 111 różnych klatek. To pomiar fizyczny, niezależny od syntetycznych testów osi i fontu.

Końcowy build: statyczna mapa Kielc 6/6, 20 802 ms przygotowania i 409 ms rysowania; na ESP32 dekoder potwierdził indeksowane PNG 4-bit. Wolny heap: 191 308 B przed modułem sieciowym, 103 816 B bezpośrednio po negocjacji TLS manifestu, 155 756 B po zamknięciu TLS, 111 496 B po alokacji dekodera i 170 852 B po zwolnieniu dekodera. Największy blok odpowiednio 110 580, 57 332, 94 196, 47 092 i 94 196 B. W serii 107 odtworzeń minimum od startu 70 968 B; najmniejszy największy blok 32 756 B, pełna pętla 1 509,48 ms, pliki PNG 0/1 i bez resetów. Pierwsze budowanie kolejki odrzuciło wszystkie prognozy (limity czasu TCP/TLS), dlatego ta seria objęła wyłącznie obserwacje. Na komputerze próbka nowcastu tego samego publicznego API dała HTTP 200, indeksowane PNG 4-bit 3 575 B, właściwy znacznik i `max-age=300`.

Drugie budowanie kolejki, bez nowej obserwacji w manifeście: 17 trafień cache, 52 pobrane brakujące kafelki, 10/18 pełnych widoków (8 obserwacji + 2 prognozy) w 125 968 ms. Najbliższą prognozę odrzucono po upływie czasu ważności, a pozostałe niepełne klatki po błędach transportu. UART potwierdził odtworzenie kolejno ostatniej obserwacji `1796828400`, prognoz `1796829600` (+20 min) i `1796830200` (+30 min) oraz powrót do najstarszej dostępnej obserwacji. W serii 39 odtworzeń 8 było prognozami. Pełna pętla średnio 7 543,38 ms; najmniejszy odnotowany największy blok 47 092 B, pliki PNG 0/1 i bez resetów. Wszystkie odtwarzane klatki miały 6/6 kafelków; bez sieci w pętli. Nie zaliczamy wizualnej oceny kolorów i podpisów po zmianie bez potwierdzenia na LCD.

## Kompilacje i budżet Flash

| Obraz | firmware.bin [B] | Różnica do II.B [B] | Wolne w slocie [B] |
|---|---:|---:|---:|
| II.B, baza | 1 261 072 | 0 | 49 648 |
| III.1: `weather-maps-stage3-static` | 1 263 840 | +2 768 | 46 880 |
| III.2: `weather-maps-stage3-history` | 1 263 760 | +2 688 | 46 960 |
| III.3: `weather-maps-stage3-nowcast` | 1 266 032 | +4 960 | 44 688 |
| III.4: `weather-maps-stage3` | 1 266 224 | +5 152 | 44 496 |

Przyrosty pomiędzy kolejnymi obrazami: +2 768, −80, +2 272 i +192 B. Końcowy obraz ma około 43,45 KiB wolnego, czyli 3 536 B ponad wymagane minimum 40 KiB. Raport linkera: 82 276 B statycznego RAM, +560 B względem II.B. Build standardowy `esp32-3248s035c-serial-com10` również przeszedł. Zachowano wyłączenie niewykorzystywanych fontów numerowanych w wariantach map.

## Powtórzenie i regresja

Chmury na końcowym buildzie: **6/6** kafelków, 32 182 ms pobierania i 1 019 ms renderowania. W tej próbie domknięto regresję, która w II.B zatrzymała się na 5/6. Powrót na Radar oraz przełączenie z LibreWXR na RainViewer: oddzielny manifest, zweryfikowany TLS dla hosta API i hosta kafelków, **6/6**, 22 062 ms przygotowania i 520 ms renderowania. Kompilacje wariantu standardowego, etapu I oraz benchmarku II również przeszły. Testy na hoście: zakres i kolejność historii/prognozy, maksymalna długość kolejki, piksele glifów na granicach kafelków oraz syntetyczne gesty przeszły.

Log: `logs/weather_maps_stage3.log`. Uruchomić `tools/record_map_diag_uart.ps1 -Test stage3 -Port COM15` (jeden proces otwiera port), następnie przez `-Send`: `mreH` z domyślnym RainViewer, `P` po zebraniu historii, po pomiarze `P2` dla Rauen; `1` wraca do Kielc. Przy wybranym LibreWXR nie wysyłać ponownie `e` bez zamiaru przełączenia. `c` sprawdza Chmury, `r` Radar, `x` powrót do pogody. Do oceny wyglądu trzeba obserwować LCD podczas co najmniej dwóch przejść przez granicę historii: pomarańczowa etykieta prognozy, czytelność nazw na granicy kafelków, biała kreska podziału i strzałki. UART potwierdza zmianę danych, nie jakość obrazu.

Otwarte testy: fizyczna utrata i odzyskanie Wi-Fi, brak microSD, brak pakietu geograficznego, konfiguracja trzech aktywnych miast oraz dotyk i pinch-to-zoom na sprawnym GT911. Test syntetyczny gestów nie jest testem panelu. Ogólne zachowanie pozostałych ustawień NVS sprawdzać osobno, bez kasowania pamięci.
