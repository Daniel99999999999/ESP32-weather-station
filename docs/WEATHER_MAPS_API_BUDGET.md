# Budżet API stacji — V.A

Stan kodu i dokumentacji dostawców: 10.12.2026. „Miesiąc” oznacza 30 dni. Liczby są szacunkami z harmonogramu kodu, nie odczytem rozliczeń konta. Dwa urządzenia mogą korzystać równocześnie; dwa adresy IP nie mnożą limitu wspólnego konta OpenWeather.

## Zadania cykliczne

W komórkach: średnia **/min | /h | /dobę | /30 dni** w stanie ustalonym, po udanym odczycie. Jeden request na odczyt, o ile nie wskazano inaczej.

| Usługa | 1×2 miasta | 1×3 miasta | 2×2 miasta | 2×3 miasta |
|---|---:|---:|---:|---:|
| OpenWeather: aktualna, co 20 min/miasto | 0,10 / 6 / 144 / 4320 | 0,15 / 9 / 216 / 6480 | 0,20 / 12 / 288 / 8640 | 0,30 / 18 / 432 / 12960 |
| OpenWeather: prognoza 5 dni, co 20 min/miasto | 0,10 / 6 / 144 / 4320 | 0,15 / 9 / 216 / 6480 | 0,20 / 12 / 288 / 8640 | 0,30 / 18 / 432 / 12960 |
| OpenWeather razem, bez kafelków | 0,20 / 12 / 288 / 8640 | 0,30 / 18 / 432 / 12960 | 0,40 / 24 / 576 / 17280 | 0,60 / 36 / 864 / 25920 |
| WAQI: co 20 min/miasto; fallback ×2 | 0,10 / 6 / 144 / 4320 | 0,15 / 9 / 216 / 6480 | 0,20 / 12 / 288 / 8640 | 0,30 / 18 / 432 / 12960 |
| PAA **lub** BfS: co 30 min/aktywnie wybrane miasto | 0,033 / 2 / 48 / 1440 | 0,033 / 2 / 48 / 1440 | 0,067 / 4 / 96 / 2880 | 0,067 / 4 / 96 / 2880 |
| SNTP: co 3 h, po synchronizacji i przy stabilnym Wi-Fi | 0,0056 / 0,33 / 8 / 240 | 0,0056 / 0,33 / 8 / 240 | 0,011 / 0,67 / 16 / 480 | 0,011 / 0,67 / 16 / 480 |

- [Harmonogram](../src/app_config.h) i [arbitraż](../src/main.cpp): stały slot 750 ms pomiędzy synchronicznymi jobami; każdy z czterech serwisów ma swoją kolejkę. Menu, overlay i zajęta mapa ograniczają ruch. Jedna stacja nie uruchamia tych jobów jednocześnie; obie stacje mogą odpytywać dostawcę w tej samej chwili.
- Błędy aktualnej pogody i prognozy: ponawianie po 60 s na miasto i usługę, razem teoretycznie 4/6/8/12 HTTP/min dla czterech scenariuszy (realnie wolniej przy timeoutach). AQI: po 60 s, do dwóch GET na próbę (ID i nazwa), również do 4/6/8/12 HTTP/min. Bez Wi-Fi serwisy nie zaczynają pobrania. Po połączeniu zaległe zadania mogą wykonać się bliżej siebie.
- RAD: jeden GET na próbę; Kielce/Tarnowskie Góry to PAA, Rauen to BfS. Start po 45 s, ponawianie po błędzie co 5 min, po zmianie aktywnego miasta nowa próba może nastąpić już po 5 s; przełączanie miast może więc istotnie podbić ruch. Nie ma cyklicznego pobrania RAD wszystkich miast ani dodatkowego zapytania z ekranu Debug.
- Wyłączone trzecie miasto: [alokacja](../src/city_runtime.cpp), kolejki aktualnej/prognozy/AQI używają `activeCityCount()`, a job RAD odrzuca brak `cityRuntime`. Przed zwolnieniem aktywnego opcjonalnego miasta UI przechodzi na pierwsze. UART map ogranicza miasto tym samym licznikiem. Szczegóły testu sprzętowego są w raporcie V.A.
- Inny ruch: boot/reconnect DHCP, sondy DNS OpenWeather przy weryfikacji statycznego profilu, DNS NTP przy ręcznym zastosowaniu profilu, DNS nazw usług przy właściwych żądaniach. SNTP używa `pool.ntp.org`, `time.google.com` i `time.nist.gov` jako serwerów z rezerwą, nie trzech żądań w każdym cyklu. Start, straty Wi-Fi i brak odpowiedzi zwiększają tę liczbę. OTA/mDNS to ruch lokalny, nie abonament API. Z bibliotek stacji nie są wywoływane usługi Aeris, MetOffice, One Call ani ThingSpeak.
- Opcjonalny jitter: niezależny dla stacji losowy start 0–30 s oraz dodatnie 0–20 s po udanym cyklu dałyby mniej skumulowane starty bez naruszania okresu minimalnego. Nie wdrożono w V.A; ważniejszy przy intensywnych mapach jest wspólny budżet konta i kontrola częstotliwości błędów. Nie potrzeba synchronizacji ani serwera pośredniczącego.

## Mapy na żądanie

Bez otwierania map: 0 żądań dla każdego scenariusza miast. Poniżej przykład użycia **na urządzenie** (6 kafelków w typowym widoku, licząc brakujące; maksimum widoku 9). Dwa urządzenia = dwukrotna liczba łącznie, nie dwa razy większy ruch na pojedynczym IP. Liczba aktywnych miast nie mnoży ruchu map w tle.

| Produkt i założenie | /min średnio | /h średnio | /dobę | /30 dni |
|---|---:|---:|---:|---:|
| Chmury: 4 widoki/dobę, 6 nietrafień cache | 0,017 | 1,00 | 24 | 720 |
| RainViewer: 1 katalog 13 klatek i 3 przyrosty po 1 klatce/dobę; 4 manifesty | 0,069 | 4,17 | 100 | 3000 |
| LibreWXR: 1 pełen katalog 13+8, 1 manifest/dobę | 0,088 | 5,29 | 127 | 3810 |
| Burze 4×4: 4 widoki/dobę (HTTP) | 0,0028 | 0,17 | 4 | 120 |
| Burze 4×4: te same widoki (rozliczane lokalizacje) | 0,044 | 2,67 | 64 | 1920 |
| Burze 8×8: te same widoki (HTTP / lokalizacje) | 0,011 / 0,178 | 0,67 / 10,67 | 16 / 256 | 480 / 7680 |

- **Chmury:** segment czasu i maksymalna świeżość lokalna 15 min, dodatkowo ograniczona nagłówkami HTTP. Odświeżanie ręczne ma blokadę 15 s, ale przesunięcie/zoom/zmiana miasta nie korzystają z tej blokady; świeże kafelki trafiają w SD, bez sprawnej SD program pobiera tylko środkowy. Próba ręcznej odnowy czterech odrębnych, zimnych widoków/min to do 36 kafelków/min na urządzenie, 72/min dla dwóch z tym samym kluczem, jeszcze bez pogody. Nie włączać automatycznego odświeżania bez ogranicznika.
- **Radar:** zwykle najwyżej 1 manifest na 120 s dla aktywnego katalogu (wymuszenie widoku może go odpytać wcześniej). W czasie odtwarzania przegląd katalogu ok. co 10 min; animacja jest z lokalnych plików. Zimny viewport 9 kafelków to do 118 HTTP dla RainViewer lub 190 dla LibreWXR łącznie z manifestem, niekoniecznie w jednej minucie. Mniejszy limit historii ogranicza serię. Ważny wpis cache pomija GET; Libre nowcast wymaga pasującej migawki, nie tylko tego samego czasu. 429 przerywa serię i odracza następne pobranie z uwzględnieniem `Retry-After`. Jedna porcja ma budżet dwóch błędów transportowych, nie nieskończone ponawianie.
- **Burze:** 16/36/64 lokalizacji, 1/3/4 GET w partiach do 16 punktów. Ręczne odświeżanie, aktywacja warstwy i zmiana widoku są ograniczone do zaplanowania jednej serii na 60 s; nie ma automatycznej kolejnej serii po wygaśnięciu. Migawka RAM ważna do 900 s i ograniczona nagłówkami, zmiana godziny kosztuje 0 GET. Przy serii 8×8 co minutę: do 4 HTTP/min i 64 lokalizacji/min (3840/h); limit lokalny 7680 lokalizacji/24 h od pierwszego żądania, liczony także dla wysłanej nieudanej partii. To ogranicznik procesu, reset urządzenia go zeruje i **nie** zeruje budżetu dostawcy.
- Automatyczne odświeżanie Chmur/Burz nie jest potrzebne do V.A. Jeśli stanie się opcją, ograniczyć do widocznej warstwy i odświeżać najwcześniej po 15 min (Chmury) / 30 min (Burze), tylko przy wygaśnięciu, z zachowaniem `Retry-After` i oddzielnym pomiarem użycia API. Samo odtwarzanie radaru nie daje gwarancji kompletnej klatki po awarii transportu.

## Limity i warunki

| Dostawca | Ograniczenia i decyzja |
|---|---|
| [OpenWeather](https://openweathermap.org/price) | Free: 60/min i 1 000 000/miesiąc. Liczyć aktualną, prognozę i Weather Maps 1.0 razem dla wspólnego konta/klucza; nie jest to limit One Call. Maks. podstawowy 2×3 daje ~25 920/miesiąc, ale równoległe zimne serie kafelków mogą przekroczyć limit minutowy. Faktycznego planu klucza nie weryfikowano. |
| [WAQI](https://aqicn.org/data-platform/token/) | Wymaga tokena, dokumentacja podaje domyślne 1000/s i warunki użycia/atrybucji. Bez wglądu w konkretny token nie potwierdzono przypisania limitu do tokena, aplikacji lub IP. Nie zakładać, że różne IP powielają budżet. Brak trwałego archiwum AQI. |
| [PAA](https://www.gov.pl/web/paa/procedura-powiadamiania-ludnosci-na-wypadek-zdarzenia-radiacyjnego-i-podstawowe-zasady-ochrony-radiologicznej) / [BfS](https://www.imis.bfs.de/geoportal/resources/sitepolicy.html) | PAA odsyła do publicznego portalu pomiarów, brak znalezionej liczbowej kwoty używanego endpointu. BfS udostępnia WFS na danych otwartych z atrybucją, brak znalezionej liczbowej kwoty. Nie jest to gwarancja nieograniczonego ruchu. |
| [RainViewer](https://www.rainviewer.com/api/transition-faq.html) | 100 zapytań **na IP/min**, zoom do 7, obserwacje z okna ok. 2 h, bez publicznego nowcastu i IR. Dwie różne sieci rozdzielają koszyki IP, nie zmieniają warunków użytkowania. Kontrolować burst przy zimnym cache; na start zalecane 6 klatek przy intensywnych testach. |
| [LibreWXR](https://librewxr.net/#data-licensing) | Brak publicznie gwarantowanej kwoty, test nie jest kontraktem. Zachować limity użytkowania publicznego, weryfikować 429 i atrybucję produktów (CC BY 4.0, włoskie kafelki DPC mają share-alike). Brak dowodu stałej liczby obserwacji albo nowcastu niezależnie od miejsca i chwili. |
| [Open-Meteo](https://open-meteo.com/en/terms) ([rozliczenia](https://open-meteo.com/en/pricing)) | Publiczna/niekomercyjna usługa ogranicza IP oraz aplikację: 600/min, 5000/h, 10 000/dobę, tabelarycznie 300 000/30 dni. Przeliczać lokalizacje, liczbę pól i długość prognozy, a nie same HTTP. Dwa IP nie są gwarancją podwojenia limitu aplikacji. Dwie stacje ustawione na 8×8 i stale odświeżane mogą przekroczyć wspólny budżet aplikacji; pozostawić 4×4 domyślne i odświeżanie na żądanie. |

Bezpieczeństwo przed wydaniem: ścieżki map używają zweryfikowanego TLS. W starszych usługach wykryto plain HTTP z kluczem OpenWeather (aktualna/prognoza) i TLS bez weryfikacji certyfikatu (AQI/PAA/BfS). To stan zastany, nie zmiana V.A; przed RC zaplanować osobne pomiary zweryfikowanych połączeń i testy na słabej sieci. Nie wypisywać tokenów, pełnych adresów ani odpowiedzi autoryzacji do logów.
