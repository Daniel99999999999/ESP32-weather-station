# Mapy pogodowe, etap II.A: animacja Radaru

## Zakres i komendy

`weather-maps-stage2` zawiera eksperymentalny odtwarzacz PNG. `weather-maps-stage2-bench` dodatkowo porównuje PNG i RGB565 na identycznych syntetycznych danych. Oba są poza `default_envs`; wersja standardowa nadal nie zawiera map, a etap I.B nie zawiera animacji. Nie zmieniono partycji, GPIO, LittleFS ani formatu `europe.wxgeo`.

COM15, 115200. `mr` otwiera Radar. `P` włącza lub pauzuje odtwarzanie, `H` zbiera historię bez włączania, `[` / `]` zmieniają klatkę, `S` przełącza 1000/750/500 ms, `x` wraca do pogody miasta. `mrl` otwiera lokalny podkład bez połączenia, `B` w benchmarku rozpoczyna lub anuluje pomiar. Nie otwierać portu w dwóch monitorach. Dotychczasowe gesty i sterowanie mapą są zachowane; fizyczny dotyk nie jest częścią tego testu.

## Dane i arbitraż

[Weather Maps API](https://www.rainviewer.com/api/weather-maps-api.html) opisuje około dwóch godzin historii i podaje host oraz ścieżkę każdej klatki. Wczytujemy wyłącznie `past`. Ograniczony katalog zachowuje maksymalnie 13 unikatowych znaczników czasu w kolejności rosnącej. Identyfikator ścieżki jest nieprzezroczysty; akceptujemy bezpieczną względną ścieżkę na dokładnie zweryfikowanym hoście, nie wyciągamy czasu z URL. Zgodnie z [zasadami RainViewer](https://www.rainviewer.com/api.html) zachowujemy atrybucję, osobisty/edukacyjny zakres użycia i ograniczamy powtórne żądania.

Przed historią wyświetlany jest zwykły widok najnowszej klatki. Historia, uruchamiana osobno, sprawdza istniejące kafelki od najnowszej klatki, pobiera wyłącznie braki po jednym połączeniu Keep-Alive (o ile serwer go nie zamknie), a do odtwarzacza przekazuje tylko kompletne widoki. Retencja to najwyżej 7200 s od znacznika klatki i nie więcej niż zezwalają nagłówki cache. `Retry-After` dla 429 obsługuje sekundy i datę HTTP; aplikacja nie ponawia pobrania aż do upływu odroczenia. Gest zmieniający viewport, zoom, miasto lub warstwę zatrzymuje animację i zgłasza anulowanie pracy. Anulowanie działa pomiędzy zapytaniami, trwające TLS ma własny limit czasu.

Dekoder PNG i geometria są ponownie wykorzystywane w pętli odtwarzania tego samego widoku. Przed odświeżeniem historii obie alokacje są zwalniane. Prace są sekwencyjne (TLS → SD → dekoder/TFT); nie implementowano jednoczesnego RGB565 i TLS. Czas rysowania całej poprzedniej klatki ma pierwszeństwo przed ustawionym interwałem. Klatki nie są odtwarzane równolegle.

## Konstrukcja pomiaru A/B

- A: dwie syntetyczne klatki PNG (indeksowana z alfa i RGBA) na SD, pełny viewport 320 × 288, wspólny podkład ładowany raz. 100 odrysowań tym samym dekoderem używanym przez animację. Powtórzenie wzorców na kafelkach ogranicza rozmiar danych testowych, więc wyniki nie zastępują pomiaru realnej klatki.
- B: te same dwa obrazy po kompozycji w RGB565, po 184 320 B danych na klatkę. Przygotowanie zapisuje pasy obrazu z dekodera PNG, bez RAM na cały viewport. Nagłówek `WXR1` (32 B) zawiera klucz warstwy, czasu, współrzędnych viewportu, wymiarów, zoomu, stylu/palety i CRC geometrii. Podpisy są dorysowywane przy wyświetlaniu, tak samo w obu wariantach. 25 odrysowań dla każdego bloku: 1, 4, 8, 16 KiB, 100 łącznie.
- Pliki pomiarowe są syntetyczne, tworzone z `O_EXCL` i usuwane po pomiarze lub anulowaniu; nie zapisujemy przeliczonych klatek dostawcy. Produkcyjny cache RGB565 wymagałby dodatkowo kontroli retencji na starcie po utracie zasilania i testu integralności payloadu. Benchmark nie wysyła żądań w trakcie odtwarzania. Dane z UART: `logs/weather_maps_stage2.log`.

## Wyniki na ESP32 (COM15)

| Wariant | Klatki | Średnia / minimum [ms] | Średnie / maks. obliczone FPS | SD / TFT [ms na klatkę] | Min. wolny heap / min. największy blok [B] |
|---|---:|---:|---:|---:|---:|
| A: PNG | 100 | 300,0 / 261,0 | 3,33 / 3,83 | 8,3 / 88,1 | 106 844 / 47 092 |
| B: RGB 1 KiB | 25 | 738,1 / 735,2 | 1,35 / 1,36 | 403,6 / 80,6 | 167 524 / 94 196 |
| B: RGB 4 KiB | 25 | 490,5 / 487,8 | 2,04 / 2,05 | 255,8 / 64,8 | 163 512 / 94 196 |
| B: RGB 8 KiB | 25 | 424,9 / 422,9 | 2,35 / 2,36 | 227,8 / 62,0 | 161 716 / 94 196 |
| B: RGB 16 KiB | 25 | 406,2 / 402,7 | 2,46 / 2,48 | 214,9 / 60,5 | 153 524 / 77 812 |

A: przygotowanie dwóch wejściowych plików PNG 390 ms, łącznie 1 737 B; oddzielnie odczyt podkładu 22,0 ms i przycięcie 0,5 ms. B: przygotowanie 30,94 s na klatkę, 61,95 s łącznie, z tego około 30,68 s na klatkę w operacjach zapisu/seek. Dwa pliki zajęły 368 704 B z nagłówkami. Przy końcu testu wolne 189 196 B, największy blok 110 580 B; rekordowe minimum heap w trakcie mierzonego uruchomienia 90 064 B. Brak resetu/WDT w logu serii. `SD` w tabeli A to czas odczytu PNG (bez osobnego koszyka otwarć/seek), `TFT` to transfer rastra w obu wariantach, czas całkowity obejmuje również podpisy i odstępy wynikające z pętli UI wewnątrz klatki. FPS wynika z czasu klatki, nie z nagrania obrazu.

**Wybór: PNG.** Ta implementacja RGB ma za drogi etap przygotowania i większy magazyn. Syntetyczne PNG mają małe, wielokrotnie używane pliki, więc 300 ms nie jest gwarancją dla rzeczywistej historii. Zachowujemy RGB jako punkt odniesienia, nie jako produkcyjny drugi cache. Obiektywna ocena migotania i smużenia wymaga obserwacji LCD lub nagrania; UART nie może jej zastąpić.

## Rzeczywista historia RainViewer, 2026-12-08

Na COM15 w wariancie benchmarkowym manifest zawierał 12 klatek. Najnowszy widok pojawił się pierwszy: 6/6 kafelków, 18 876 ms przygotowania i 503 ms renderowania. Osobny przebieg historii trwał 91 127 ms. Zanotowano 12 trafień cache, 60 nowych kafelków oraz jedno połączenie TLS do hosta kafelków. Do kolejki zakwalifikowano 11 z 12 klatek, bez błędu HTTP. Log nie zawiera rozpoczęcia odtwarzania rzeczywistych klatek. Seria A/B obejmowała wyłącznie dane syntetyczne.

Otwarte: co najmniej 100 odtworzeń z aktualnej rzeczywistej historii na końcowym buildzie, regresje Chmur, utraty i odzyskania Wi-Fi, braku SD lub podkładu, awarii TLS i wszystkich aktywnych miast, ocena obrazu na LCD oraz fizyczny dotyk na sprawnym panelu. Nie testowano współbieżności RGB565 i TLS.

## Flash i kolejne decyzje

Referencja I.B: 1 268 752 B, zapas 41 968 B. Wersja II.A nadal używa wbudowanego fontu map, zewnętrznego podkładu, pojedynczej tablicy stacji, CRC z ROM, tej samej biblioteki PNG, tego samego cache oraz kontrolki map z I.B. Kod eksperymentu RGB jest dostępny wyłącznie z flagą `WEATHER_MAPS_ANIM_BENCH`.

Obraz użyty do testu A/B: 1 280 192 B, zapas 30 528 B. Odtwarzacz bez kodu benchmarku (build porównawczy): 1 274 624 B, zapas 36 096 B, przyrost 5 872 B względem I.B. Próba LTO i łączenia stałych nie odzyskała brakujących kilobajtów (obraz 1 274 592 B). Nie wdrażamy tych flag. Oba warianty pozostają eksperymentalne, bo nie osiągają wymaganego 40 KiB zapasu.

Ostatnie skompilowane obrazy: `weather-maps-stage2` 1 274 768 B (35 952 B wolne, +6 016 B względem I.B) i `weather-maps-stage2-bench` 1 280 384 B (30 336 B wolne). Nie były użyte w powyższym przebiegu sprzętowym. Potwierdzono też kompilację wersji standardowej (1 199 168 B) i I.B (1 268 752 B). Nie publikowano przez OTA.

Z mapy linkera pierwszego builda II.A: `weather_maps.cpp.o` 16 146 B, `weather_maps_fetch.cpp.o` 11 457 B, `weather_tile_cache.cpp.o` 3 551 B. Koszt animacji skupia się w kolejce/sterowaniu i pobieraniu historii; nie pojawiła się nowa ciężka biblioteka. Największe pozostałe koszty, biblioteki sieciowe, FatFS, mbedTLS i warianty newlib `printf`/`scanf`, obsługują również istniejące funkcje. Bezpieczne dalsze kierunki to wspólny enumerator kafelków dla widoku i historii, jeden formatter stopki, redukcja logów tylko w buildzie użytkowym oraz kontrolowany test opcji kompilatora. Nie wycinamy funkcji stacji, walidacji TLS ani obsługi kart.
