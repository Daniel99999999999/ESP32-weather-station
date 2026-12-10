# Mapy pogodowe, etap IV: potencjał burzowy

## Zakres i interfejs

`weather-maps-stage4` to osobny wariant eksperymentalny. Zastosowano układ z makiety „Burze”: modelowa mapa, lokalne przełączanie godzin, legenda z osobnym szarym kreskowaniem braków i napis „Prognoza modelowa - nie ostrzeżenie”. Kontrolki centrowania i odświeżania pozostają dostępne. Makieta osi czasu radaru z etapu III jest osobnym wzorcem; nie zastępowano nią pozostałych ekranów.

Widok pobiera cztery godziny (bieżąca + trzy), pokazuje ich czas ważności w czasie lokalnym. Zwykła odpowiedź Open-Meteo zawiera `generationtime_ms`, czyli czas przetwarzania żądania, a nie czas wydania modelu. LCD nie podaje go jako godziny wydania. Nie ma animacji automatycznej Burz ani warstwy rzeczywistych wyładowań.

## Open-Meteo i spójny model

[DWD ICON API](https://open-meteo.com/en/docs/dwd-api), [dokumentacja ogólna](https://open-meteo.com/en/docs). Sprawdzone rzeczywiste czterogodzinne odpowiedzi dla Kielc, Rauen i Tarnowskich Gór, 9 grudnia 2026:

| Model | Kielce / Rauen / Tarnowskie Góry | CAPE / CIN | WMO / opad / wiatr 10 m (prędkość i kierunek) | LPI |
|---|---|---|---|---|
| ICON-EU | 200 / 200 / 200 | liczby / liczby | liczby | `null` we wszystkich 12 próbkach |
| ICON-D2 | 400 / 200 / 400 | liczby w Rauen | liczby w Rauen | liczby w Rauen (0,0 w próbie) |
| ICON Global | 200 / 200 / 200 | CAPE liczby, CIN `null` we wszystkich 12 próbkach | liczby | `null` we wszystkich 12 próbkach |

Dla przykładu: w pierwszej godzinie ICON-EU Kielce miały WMO 3 i 0,00 mm, Rauen 61 i 0,70 mm, Tarnowskie Góry 3 i 0,00 mm; CAPE i CIN w tych trzech próbkach wynosiły po 0,0. W Rauen sam opad nie podniósł wyniku do kategorii burzowej. Wersja stacji pobiera tylko CAPE, CIN, kod WMO i opad dla jednego modelu ICON-EU (~7 km), bez mieszania modeli komórek. LPI nie wchodzi do tego wyniku i nie jest zastępowany zerem. Wiatr 10 m sprawdzono, ale nie jest zastępstwem uskoków pionowych, więc nie dodaje punktów. TLS pozostaje zweryfikowany; łańcuch z komputera prowadzi od certyfikatu Open-Meteo przez Let's Encrypt YE2 i ISRG Root YE/X2 do dotychczasowego ISRG Root X1.

## Klasy i geometria

Klasy oznaczają zgodność sygnałów modelowych, nie procent, prawdopodobieństwo ani natężenie zagrożenia. [NOAA JetStream](https://www.noaa.gov/jetstream/upperair/severe-weather) wyjaśnia rolę energii CAPE i bariery CIN; [opracowanie ESSL/ECMWF](https://www.ecmwf.int/sites/default/files/elibrary/2019/19278-overview-convective-available-potential-energy-and-convective-inhibition-provided-nwp-models.pdf) opisuje różnice reprezentacji obu pól między modelami. Wartości graniczne są orientacyjne i służą wyłącznie czytelności warstwy; nie są progami ostrzegania. WMO 95/96/99 to sygnał burzy w modelu, nie zarejestrowane wyładowanie. Godzinowy opad zawiera też składniki niekonwekcyjne i sam niczego nie dowodzi.

- Brak lub niespójny czas, `null`, nieliczbowa wartość któregokolwiek z czterech pól: szare kreskowanie.
- Niski bez kodu burzy: CAPE <100 J/kg albo |CIN| ≥100 J/kg. Słaby: pozostałe sytuacje bez opadu ≥0,2 mm lub z CAPE <500 J/kg.
- Umiarkowany: CAPE ≥500 J/kg, |CIN| <100 i opad ≥0,2 mm. Wysoki: dodatkowo CAPE ≥1000 i |CIN| <50, albo sam kod modelowej burzy przy kompletnych polach.
- Bardzo wysoki: kod modelowej burzy z CAPE ≥1000, |CIN| <50 i opadem ≥0,2 mm. To opis zbieżności sygnałów, nie kategoria ostrzeżenia.

Test hosta obejmuje zimowy opad bez konwekcji, przypadki progowe, dwa znaki CIN, `NaN` oraz odwrotną projekcję dla Kielc i Rauen. Nie wykonano walidacji klimatologicznej ani weryfikacji skuteczności progów na archiwalnych burzach. Kafelki są tu liczone jako kolor środka komórki Web Mercator, bez interpolowania braków. Podkład i etykiety są składane w tym samym wierszu wyświetlacza co kolor, bez pobierania PNG i bez framebufferu.

## Rozdzielczość i pamięć

Na komputerze, widok Kielc Z6, 16 lokalizacji na żądanie, cztery godziny i cztery pola:

| Siatka | Żądania / lokalizacje | Odpowiedzi [B] | Czas łączny [ms] | Jawne null w użytych polach |
|---|---:|---:|---:|---:|
| 4×4 | 1 / 16 | 8 167 | 827 | 0 |
| 6×6 | 3 / 36 | 18 370 | 1 199 | 0 |
| 8×8 | 4 / 64 | 32 645 | 1 470 | 0 |

Domyślna 4×4: najniższy koszt i najwyraźniejsze granice obszarów; `6` i `8` pozostają opcjami pomiarowymi UART. W Z6 widoczne komórki są o wiele większe niż siatka modelu; nie interpolujemy wniosków o pojedynczej burzy z tak rzadkiego próbkowania. JSON jest parsowany strumieniowo. Dwie migawki (wynik zadania i ostatni kompletny widok) zajmują po 272 B także dla mniejszej siatki. Do 16 lokalizacji w jednej odpowiedzi, limit 16 384 B na treść bez przechowywania całej treści. Brak korzyści z przełączania godzin z SD przy 272 B w RAM; SD tylko dla geometrii i dotychczasowych kafelków. Brak zapisu prognoz do LittleFS/NVS.

[Warunki Open-Meteo](https://open-meteo.com/en/terms) i [naliczanie zapytań](https://open-meteo.com/en/pricing): publiczny endpoint bez klucza jest do użytku niekomercyjnego, z limitami 600/min, 5 000/h i 10 000/dzień. Partie nie są traktowane jako jedna rozliczana lokalizacja. Stacja ogranicza start cyklu do raz na 60 s i w RAM do 7 680 lokalizacji na dobę na urządzenie, uwzględnia odpowiedź 429 i nie uruchamia cyklicznego pobierania tylko dlatego, że widok jest otwarty. Pamięta ostatni widok przez maks. 15 minut, krócej przy krótszych nagłówkach HTTP. Danych wygasłych nie przedstawia jako aktualnych; po wyjściu poza czterogodzinne okno warstwa znika. Ten limit lokalny nie gwarantuje zmieszczenia się w limicie wielu urządzeń za jednym IP.

## LibreWXR: pomiar i cache

Pomiary bazowe na COM15, etap III, 750 ms: 109 pełnych odtworzeń (37 prognoz), 18 unikatowych klatek, brak resetów lub brakujących kafelków w pętli. Średnio 516,84 ms renderu, p95 611 ms, 1,324 kl./s; minimum wolnego heap 70 952 B, najmniejszy największy blok 47 092 B, pliki PNG 0/1 po klatce / równocześnie. Katalog miał 12 obserwacji i 6 prognoz, pełne 18/18 w 91 216 ms, 53 trafienia SD i 55 pobrań. W starym logu nie mierzono czasu pierwszej prognozy bezpośrednio: obserwacje kończyły się około 32 s od startu zadania, więc pierwsza gotowa prognoza pojawiła się dopiero po tej granicy. Poprzedni gorszy przebieg III: 10/18 w 125 968 ms.

Wariant IV żąda najnowszej obserwacji, następnie nowcastu od najbliższego czasu, a dopiero potem starszej historii. W animacji kolejność pozostaje rosnąca. Pierwszą pełną prognozę zmierzono po 13 325 ms od startu zadania H. To czas uzyskania kompletnego widoku w cache, nie czas pojawienia się całej osi (oś dostaje kolejkę po zakończeniu zadania). Porównanie terenowe nie jest kontrolowanym A/B: manifesty, stan cache i warunki transportu różniły się.

Przebieg z priorytetem prognozy: 4/18 w 54 708 ms, w tym 1 obserwacja i 3 prognozy; 6 trafień cache, 21 pobranych kafelków, 4 negocjacje TLS. Spośród 6 prognoz jedna miała 3/6 i dwie zostały odrzucone po wyczerpaniu budżetu transportowego. Pozostałe 11 obserwacji nie skompletowało się w tym przebiegu. Odtwarzacz pokazał obserwację, trzy prognozy po kolei i powrót do obserwacji. Priorytet poprawił czas uzyskania pierwszej prognozy, ale ten pomiar nie wykazał większej kompletności całej historii.

Dwa pobrania manifestu w odstępie 10 s miały `generated=1796830576` i `1796830586`, a tablice `radar.nowcast` z czasami i ścieżkami były identyczne. Nie dowodzi to identyczności pikseli. [Kod publicznego API](https://github.com/JoshuaKimsey/LibreWXR/blob/main/src/librewxr/api/routes.py) używa czasu generowania odpowiedzi, a ścieżki wariantu publicznego zawierają czas ważności, nie wersję produktu. Poprawnym przyszłym usprawnieniem jest stabilny identyfikator przebiegu, albo warunkowe sprawdzenie ETag **każdego** kafelka dla danego widoku i parametrów. Potwierdzono 200 z ETag, a następnie 304 dla jednego kafelka, przy zachowaniu cytowanej wartości nagłówka. ETag pojedynczego kafelka nie potwierdza reszty widoku. Na razie zachowano rozdzielenie prognoz kluczem migawki. Czas ważności jest osią prognozy, a `Cache-Control`/`Age` wyznaczają jej świeżość i dopuszczalne ponowne użycie; aplikacja dodatkowo nie odtwarza wygasłej prognozy jako obserwacji. Nie przedłużano retencji ani nie wyłączano TLS.

## Rzeczywiste wyładowania: analiza, bez implementacji

- [LibreWXR](https://github.com/JoshuaKimsey/LibreWXR/blob/main/docs/configuration-reference.md): lekki endpoint punktowy `/v2/lightning` z filtrem bbox. GOES GLM nie daje pokrycia Europy, a MTG LI wymaga konfiguracji konta EUMETSAT u operatora. Publiczny test bbox obejmującego oba kraje zwrócił HTTP 200 i pustą kolekcję; nie potwierdza aktywnego europejskiego źródła ani braku wyładowań. Publiczna instancja działa best-effort i ma [warunki normalnego użycia](https://librewxr.net/terms.html).
- [EUMETSAT MTG LI L2](https://api.eumetsat.int/data/browse/collections/EO%3AEUM%3ADAT%3A0691?format=html) obejmuje oba kraje. Produkty zdarzeń to NetCDF, a dostęp do pobrań operacyjnych wymaga konta/uwierzytelnienia; częstotliwość zależy od produktu i dystrybucji. [Specyfikacja formatu](https://user.eumetsat.int/s3/eup-strapi-media/MTG_LI_Level_2_Format_Specification_12c067c926.pdf). Preferowany wariant: zewnętrzny filtr bbox i lekki endpoint zwracający punkty, nie NetCDF na ESP32. Przy reemisji sprawdzić politykę konkretnej kolekcji i atrybucję.
- [IMGW PERUN/LIGHTNING](https://meteo.imgw.pl/cmm/?page_id=6948) publikuje mapy sum z 10 minut dla Polski. Nie znaleziono w [publicznym API IMGW](https://danepubliczne.imgw.pl/pl/apiinfo) udokumentowanego, otwartego strumienia pojedynczych uderzeń o potwierdzonych warunkach ponownego użycia. [DWD](https://rcc.dwd.de/DWD-GCOS/EN/publications/inventarbericht/gcos-germany_inventoryreport_2023_lowres.pdf?__blob=publicationFile&v=3#page=35) licencjonuje zdarzenia od operatorów; otwarta [klimatologia DWD](https://opendata.dwd.de/climate_environment/CDC/grids_europe/monthly/lightning) to miesięczne siatki, nie aktualny JSON punktowy. [Blitzortung](https://www.blitzortung.org/en/compendium.php) opisuje dane chronione; nie zakładamy prawa do nieautoryzowanego dostępu ani redystrybucji.

Rekomendacja dla osobnego etapu: najpierw potwierdzić realny strumień MTG LI z metadanymi pokrycia i świeżości, potem użyć lekkiej warstwy punktowej ze sprawdzonymi limitami i licencją.

## Flash, tryby i testy

| Obraz | firmware.bin [B] | Zapas [B] |
|---|---:|---:|
| Etap III | 1 266 224 | 44 496 |
| IV: sama zmiana kolejności radaru | 1 266 512 | 44 208 |
| IV: radar i Burze, pierwsza kompilacja | 1 274 688 | 36 032 |
| IV: radar i Burze, stałoprzecinkowa projekcja i poprawka diagnostyczna | 1 273 744 | 36 976 |
| IV: radar i Burze, stały nagłówek | 1 273 840 | 36 880 |

Pierwsza próba Burz wywołała watchdog w `maps-io` przed komunikatem o wyniku DNS/TLS. Poprawka eliminuje obliczanie trygonometrii w zadaniu (tablica odwrotnej projekcji i interpolacja: maks. błąd około 0,00056° w zakresie widoku), mierzy punkt rozpoczęcia żądania, zwiększa stos zadania Burz o 4 KiB i oddaje czas systemowi pomiędzy porcjami parsera. Watchdog oraz weryfikacja TLS pozostają aktywne. Sam log pierwszej usterki nie identyfikuje dokładnej instrukcji.

Odzyskano 944 B na projekcji i poprawce diagnostycznej, stały nagłówek dodał 96 B. Końcowy zapas 36,02 KiB to o 4 080 B mniej od wymaganego minimum. Statyczny RAM 82 852 B, +576 B względem III. Standardowy firmware nie jest zmieniany, a jego kontrolna kompilacja i kompilacja etapu III przeszły. Burze pozostają wyłącznie eksperymentalne. Kierunki optymalizacji: jeden wspólny, węższy parser sekwencji godzinowych, ujednolicenie napisów i kontrolek, oddzielenie logów diagnostycznych od wariantu użytkowego. Nie usuwać CA ani funkcji stacji, nie zmieniać tablicy partycji.

UART `m` → `b`, `4/6/8` rozdzielczość pomiarowa, `u/i` godzina wstecz/dalej, `T` 100 odrysowań lokalnych, `O` symulacja braku pobierania (nie fizyczne rozłączenie Wi-Fi), `1/2/3` miasto, `+/-` zoom, `w/a/s/d` przesunięcie, `g` centrowanie, `f` odświeżenie. `e` na Radarze przełącza dostawcę bez zapisu NVS. Atrybucja podkładu: NE = Natural Earth; dane modelowe Open-Meteo/DWD ICON-EU. Żaden wynik UART nie zastępuje testu fizycznego LCD ani dotyku.

## Pomiary ESP32

COM15 / 115200, końcowy build zapisany tylko do `app0`; zgodność tablicy partycji/metadanych startowych i hash obrazu potwierdzone. Bez zmiany NVS, LittleFS, pinów i bez OTA. Logi: `logs/weather_maps_stage3.log`, `logs/weather_maps_stage4radar.log`, `logs/weather_maps_stage4.log`.

Siatka 4×4, Kielce: HTTP 200 po zweryfikowanym TLS, 16/16 lokalizacji, 1 żądanie, 6 629 ms pobrania (5 880 ms TCP/TLS), 17,261 ms parsowania i 8 168 B treści. Render kolejnych czterech godzin w 254–257 ms, bez dodatkowego Open-Meteo. Wolny heap: 186 252 B przed zadaniem, 126 396 B po TLS, 171 108 B po zamknięciu TLS przed zwróceniem stosu zadania; największy blok 110 580 → 63 476 → 98 292 B. W teście 100 lokalnych odrysowań: średnio 254,06 ms (254–256), bez ponownego pobrania lub resetu. Symulowane offline: ponowne użycie RAM tego samego widoku i odrysowanie innej godziny bez ruchu do Open-Meteo.

| Siatka ESP32 | Lokalizacje / żądania | Pobranie [ms] | Parsowanie [ms] | Render danych [ms] | Wolny heap po TLS / po zamknięciu [B] |
|---|---:|---:|---:|---:|---:|
| 4×4 | 16/16 / 1 | 6 629 | 17,261 | 254–257 | 126 396 / 171 108 |
| 6×6 | 36/36 / 3 | 6 087 | 39,489 | 256 | 126 108 / 170 836 |
| 8×8 | 64/64 / 4 | 7 666 | 63,928 | 256 | 127 264 / 172 208 |

Brak `null` w czterech używanych polach podczas tej sprzętowej serii; obsługa `null` zweryfikowana testem hostowym, nie na żywej odpowiedzi urządzenia. Rozmiar każdej migawki 272 B. Dla każdej siatki największy blok po TLS 63 476 B, po jego zwolnieniu 98 292 B. Zapas stosu zadania raportowany przed kolejną porcją: min. odczyt 6 968 B. Czasy są próbami terenowymi, a niższy czas 6×6 od 4×4 nie dowodzi przewagi (różny czas DNS/TLS i odpowiedzi serwera). W trybie offline zmieniono miasto na Rauen, zoom i pozycję; widok celowo pozostał bez danych, bo cache Kielc nie pasował. Powrót do Kielc i Z6 ponownie trafił w cache RAM.

Użytkownik zauważył podczas pierwszego przebiegu miganie napisu „Potencjał modelowy” tylko przy rozpoczęciu. Usunięto osobne dorysowanie tytułu po każdej mapie: nagłówek rysuje się przy zmianie widoku, a wiersze omijają jego prostokąt. Podczas testowego przejścia na Chmury widoczny był sam podkład przed zakończeniem pobierania; UART potem potwierdził komplet 6/6 (28 912 ms pobrania, 892 ms renderu).

Regresja statycznych radarów: RainViewer 6/6 (20 457 ms pobrania, 459 ms renderu), LibreWXR 6/6 (19 078 ms i 348 ms); przełączenie źródła nie zmieniło preferencji NVS. W hostowej próbce 4×4 kolor warstwy Burze był jednolity z przyczyn meteorologicznych: wszystkie 16 punktów w każdej z czterech godzin miało niski potencjał. Burze nie rysują kafelków PNG. Po wgraniu końcowego obrazu ze stałym nagłówkiem ponownie pobrano 16/16, zweryfikowano TLS (15 122 ms), odrysowano warstwę w 254 ms i zostawiono ekran Burze bez automatycznego odświeżania.

Otwarte: fizyczne rozłączenie i przywrócenie Wi-Fi, sprawny dotyk/pinch, pozostałe próby bez microSD i pakietu geograficznego, konfiguracja z trzema aktywnymi miastami, ocena kontrastu i ponowna kontrola nagłówka na LCD przez obserwatora. Testując „offline” przez UART nie przerywano połączenia urządzenia z routerem.
