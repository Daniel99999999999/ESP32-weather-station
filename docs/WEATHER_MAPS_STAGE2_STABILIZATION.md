# Mapy pogodowe, etap II.B: stabilizacja animacji

## Zakres

COM15 / 115200, ESP32-D0WD-V3 v3.1 bez PSRAM, ST7796 i karta microSD. Odtwarzanie produkcyjne w tym eksperymencie korzysta wyłącznie z kafelków RainViewer PNG z SD; gotowe klatki RGB565 pozostają eksperymentem syntetycznym. USB: zapis tylko aplikacji w slocie `app0` (`0x10000`), po weryfikacji tablicy partycji i metadanych startowych. Bez zmian NVS, LittleFS, okablowania i `default_envs`. Nie użyto OTA.

## Rzeczywista animacja: pomiar przed poprawką napisów

9 grudnia 2026, Kielce, zoom 6, 6 kafelków na klatkę. W logu UART zapisano 122 pełne odtworzenia z ośmiu rzeczywistych klatek historii. Brak kolejnych żądań podczas odtwarzania i brak resetu/WDT w tej serii. Pliki PNG: 0 otwartych po każdej klatce, maksymalnie 1 równocześnie. Najniższy zarejestrowany wolny heap: 75 128 B (od startu systemu, nie wyłącznie od początku klatki); najmniejszy z odnotowanych największych bloków wewnętrznych: 34 804 B.

| Interwał | Klatki | Render: śr. / min / max / mediana / p95 [ms] | Śr. odstęp [ms] / FPS | Śr. pełna pętla [ms] | Śr. SD / PNG / alfa / TFT [ms] |
|---:|---:|---:|---:|---:|---:|
| 500 ms | 41 | 477,73 / 451 / 517 / 477 / 507 | 510,40 / 1,959 | 4 081,73 | 48,72 / 116,49 / 16,72 / 71,71 |
| 750 ms | 40 | 477,77 / 451 / 535 / 475,5 / 508 | 755,67 / 1,323 | 6 046,03 | 48,84 / 116,54 / 16,73 / 71,72 |
| 1000 ms | 41 | 477,22 / 451 / 508 / 477 / 506 | 1 003,88 / 0,996 | 8 032,45 | 48,80 / 116,48 / 16,73 / 71,70 |

`SD` to odczyt danych; `PNG` to szacunek czasu dekodera po odjęciu odczytu, seek, podkładu, mieszania oraz transferu wewnątrz wywołania. Suma czterech składników nie jest czasem całej klatki. Zdarzenie po 500 ms jest obsługiwane dopiero po zakończeniu bieżącej klatki: odnotowany najdłuższy odstęp 539 ms, bez równoległego rysowania. UART RTT (obejmuje port i host, nie dotyk): `Draw` mediana 14,4 ms, maksimum 76,2 ms, 12 prób; `Idle` mediana 22,8 ms, maksimum 45,0 ms, 24 próby.

## Rzeczywista animacja: końcowy build z poprawką napisów

Ponowny pomiar na COM15: 122 pełne odtworzenia dwunastu klatek RainViewer, po 6 kafelków. Nowszy manifest dostarczył przed serią komplet 12/12. W trakcie pomiaru nie pobierano kafelków. Nie było resetu, WDT ani odrzuconych klatek. Minimum wolnego heap od startu: 81 824 B; najmniejszy z największych odnotowanych bloków podczas odtwarzania: 47 092 B. Na pauzie wolny heap wrócił do 188 176 B w najbliższym odczycie, największy blok do 110 580 B. Pliki PNG po klatce / maksymalnie równocześnie: 0/1.

| Interwał | Klatki | Render: śr. / min / max / mediana / p95 [ms] | Śr. odstęp [ms] / FPS | Śr. pełna pętla [ms] | Śr. SD / PNG / alfa / TFT [ms] |
|---:|---:|---:|---:|---:|---:|
| 500 ms | 41 | 460,41 / 435 / 507 / 455 / 504 | 507,38 / 1,971 | 6 087,48 | 47,75 / 86,19 / 13,38 / 75,07 |
| 750 ms | 40 | 464,73 / 436 / 523 / 460 / 504 | 755,33 / 1,324 | 9 060,79 | 47,04 / 86,31 / 13,35 / 75,30 |
| 1000 ms | 41 | 463,54 / 435 / 505 / 457 / 504 | 1 005,45 / 0,995 | 12 064,00 | 48,25 / 86,25 / 13,39 / 74,98 |

UART RTT końcowego buildu: `Draw` mediana 19,2 ms, maksimum 76,5 ms (9 prób); `Idle` mediana 22,1 ms, maksimum 29,9 ms (26 prób). Przy 500 ms odstęp nie przekroczył 529 ms. Porównanie z pierwszą serią nie izoluje kosztu podpisów: katalog klatek, stopień kompresji PNG i kolorystyka opadu się zmieniły. W tej serii nie widać spadku rzeczywistej częstotliwości odtwarzania.

## Manifest i retencja

| Manifest (epoch najstarszej → najnowszej klatki) | Nowa | Widoki gotowe | Trafienia / nowe kafelki | Historia [ms] |
|---|---:|---:|---:|---:|
| 1796818200 → 1796824800 | tak | 8/12 | 6 / 42 | 46 489 |
| 1796818800 → 1796825400 | tak | 11/12 | 48 / 20 | 36 957 |
| 1796818800 → 1796825400 | nie | 12/12 | 62 / 10 | 15 652 |

Przy trzecim manifeście pobrano tylko brakujące kafelki; brak nowej klatki nie blokuje uzupełnienia poprzednich braków. Potem na pauzie wyświetlono najstarszą klatkę. UART potwierdził `frame=1796818800 removed=expired-display` po przekroczeniu limitu 7200 s. Kolejka odrzuca zbyt stare klatki i respektuje krótsze czasy z nagłówków cache. Poszczególne powody są logowane dla klatek, a niedokończona klatka nie trafia do kolejki. W II.A policzono wszystkie 72 kafelki, ale nie logowano decyzji dla klatki: upływ retencji podczas przygotowania jest możliwy, nie da się go dowieść z tamtego logu. W odrębnym przebiegu II.B z wynikiem 11/12 UART wykazał konkretny brak: najstarsza była niepełna (2/6) przy błędach transportu.

Dodatkowo na końcowym buildzie powtórzono odczyt tego samego manifestu po wyjściu z map i ponownym wejściu: 12/12 klatek, 72 trafienia cache, 0 nowych kafelków i 0 połączeń TLS do hosta kafelków podczas budowania historii (4 596 ms). Sam manifest nadal pobierany oddzielnie przez HTTPS.

## Obraz i regresja

- Nagranie z pierwszej serii pokazuje rzeczywisty zanik nazw i znaczników podczas aktualizacji kafelków, a nie tylko efekt aparatu. Kod nadpisywał podpisy i odtwarzał je po całym widoku. W poprawionej wersji rozmieszczenie napisów ustalane jest raz dla widoku, a ich niezmienne piksele trafiają do tego samego wiersza RGB565 co radar. Znika oddzielne odrysowanie nazw. Dane pogodowe nadal mogą zmienić się fragmentami; nie ma pełnego bufora mapy.
- Test syntetyczny `weather_map_label_pixels_test` sprawdza każdy glif, obie strony granicy kafelków, różne tła pogodowe i piksele krawędzi. To nie jest pomiar obrazu po poprawce. Na LCD należy obejrzeć kilka przejść i godzinę klatki przy 500 ms, potem porównać 750 i 1000 ms, pauzę oraz `[` i `]`. Zwrócić uwagę, czy nazwy pozostają widoczne także w trakcie, nie tylko pomiędzy klatkami.
- UART: `mrH` (Radar i historia), `P` (start/pauza), `S` (1000/750/500 ms, zależnie od początkowej pozycji), `[`/`]`, `+`/`-`, `w/a/s/d`, `g`, `1/2/3`, `c` (Chmury), `x` (powrót). Ręczne przejście, pauza, zmiana miasta, zoom, przesunięcie, centrowanie i lokalny podkład sprawdzono w pierwszej serii. Zarejestrowano błąd transportu TLS i powrót do zweryfikowanego połączenia. Pakiet SD i polskie nazwy są zachowane; w generowanych danych jest `Warszawa`, nie `Warsaw`.
- Regresja po wgraniu końcowego buildu: Radar statyczny 6/6; Chmury wyrenderowały 5/6 (przerwana odpowiedź dostawcy, kod transportu `-10`; ponowne zweryfikowane TLS). Nie klasyfikujemy tego jako pełne zaliczenie Chmur. Przetestowano powrót do pogody i ponowne wejście na Radar przez UART.
- Powtórzenie scenariuszy nieprzeprowadzonych w tej serii: wyłączyć testowy AP bez zmiany NVS, wykonać `f`, potem włączyć AP i ponowić. Brak SD i brak pakietu geograficznego testować tylko po wyłączeniu zasilania na osobnej karcie (osobno wariant bez karty i bez pliku, uwzględniając kopię w LittleFS). Dla trzech miast włączyć trzecie miasto w ustawieniach testowych i sprawdzić `3` oraz powrót `x`; dla dwóch pozostawić je wyłączone. Zachowanie ustawień porównać przed i po restarcie USB bez ich zapisywania przez test. Test dotyku i pinch pozostaje otwarty na sprawnym panelu. Brak osobnego przebiegu dla znacznie większej powierzchni opadu.

Log fizyczny: `logs/weather_maps_stage2b.log`. Powtórzenie serii przez `tools/record_map_diag_uart.ps1 -Test stage2b -Port COM15` i `tools/run_radar_playback_uart.ps1 -Port COM15 -FramesPerSpeed 40`; podsumowanie daje `python tools/summarize_radar_playback.py <wycinek-logu>`. Port otwiera wyłącznie skrypt rejestracji.

## Flash

| Build lub zmiana | Obraz [B] | Zapas w slocie 1 310 720 B |
|---|---:|---:|
| II.A (referencja) | 1 274 768 | 35 952 |
| Diagnostyka odtwarzania i retencji | 1 277 008 | 33 712 |
| Wspólne wyznaczanie okna kafelków | 1 276 736 | 33 984 |
| Wspólna stopka, redukcja logów i doprecyzowanie przyczyn | 1 276 336 | 34 384 |
| Końcowy II.B: bez nieużywanych fontów numerowanych i z kompozycją nazw | 1 261 072 | 49 648 |

Zapas końcowy 48,48 KiB, powyżej minimum 40 KiB, poniżej preferowanych 64 KiB. Definicje `LOAD_FONT2/4/6/7/8=0` nadal aktywowały fonty przez `#ifdef` w TFT_eSPI. Usunięto te definicje tylko w II.B; pozostają GLCD, fonty smooth, GFX i polskie znaki map. Kontrolowany build z wyłączeniem wybranych form inliningu miał 1 278 448 B i został odrzucony. Pozycje nazw zajmują 396 B statycznie plus licznik, bez nowej dynamicznej alokacji podczas odtwarzania.

## Etap III: szacunki, nie implementacja

- [LibreWXR](https://librewxr.net/docs/doc-viewer?doc=web-integration-guide): zachować jeden renderer, magazyn PNG i sekwencję HTTPS → SD → dekoder. Wstępnie 2–5 KiB Flash na dostawcę i manifest oraz 1–3 KiB zależnie od zestawu CA. Bufor manifestu do 8 KiB współdzielić; dodatkowa tablica czasów rzędu 64 B, ścieżki zależnie od długości i limitu.
- Nowcast: osobny klucz źródła i rodzaju, czas ważności rozróżniony od czasu wydania; nie mieszać przyszłych klatek z obserwacjami. Budżet kilkuset bajtów do 2 KiB Flash i niewielki dodatkowy stan kolejki, bez dodatkowego framebufferu.
- [Open-Meteo](https://open-meteo.com/en/docs): oddzielna warstwa o niskiej rozdzielczości (np. 16 × 16, 256 B na jedną siatkę oszacowanego potencjału), 4–10 KiB Flash i 1–8 KiB roboczego RAM poza TLS. Koszt zależy od liczby zmiennych i strategii pobierania. Potencjał modelowy nie jest ostrzeżeniem o burzy.

Rekomendacja: rozpocząć od kompatybilnego manifestu LibreWXR za flagą eksperymentalną po potwierdzeniu stabilności napisów na LCD. Najpierw zmierzyć osobno najmniejszy heap i ciągły blok przy TLS, dopiero potem dołożyć nowcast i rozważać Open-Meteo.
