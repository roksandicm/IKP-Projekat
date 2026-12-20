# IKP Projekat 5 — Propagator – agregator – izlaznost na izbore

Implementacija za C++17 / Windows prati dijagram dizajna (`propagator_agregator_dizajn_v*.png`)
i odeljke 2.2–2.3 zajedničke dokumentacije.

## Kompajliranje i testiranje

Iz korena repoa, za instalirani MinGW i Ninja:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

`ctest` pokreće dva testa (`student1` i `student2`). Očekivan ispis je
`100% tests passed out of 2`.

Za Visual Studio 2022 sa instaliranim C++ alatima:

```powershell
cmake -S . -B build-vs -G "Visual Studio 17 2022" -A x64
cmake --build build-vs --config Debug
ctest --test-dir build-vs -C Debug --output-on-failure
```

Visual Studio može i direktno otvoriti folder sa `CMakeLists.txt`.
Build folderi su isključeni iz Gita. Validacija je izvršena MinGW kompajlerom,
a Visual Studio/MSVC build nije proveren.

## Urađeni deo — Student 1

* `ikp_common` — protokol sa eksplicitnom serijalizacijom, TCP operacije sa rokovima,
  učitavanje i validacija topologije.
* `ikp_student1` — TP, TS, HashMap potomaka, izlazni FIFO (`outbound_queue.h/.cpp`) i
  planiranje ruta. `connect_children` ponavlja povezivanje dok dete ne počne da sluša.
* `data_source` — slanje upita i prikaz rezultata i statusa.
* `student1_tests` — testovi struktura, rutiranja, TCP prenosa, izvršnog programa
  izvora i gašenja. Rekurzivni test šalje 10.000 upita kroz dva propagatora.

Sve kolekcije su sopstvene implementacije. Sinhronizacija koristi Windows
kritične sekcije, condition variables i Interlocked operacije.
Šablonska `HashMap<Key, Value, Hash>` je u zaglavlju jer je šablon. Ostale komponente
(mreža, protokol, topologija, izlazni red, transport, rutiranje) imaju odvojene `.h` i
`.cpp` fajlove, a javne metode su dokumentovane u zaglavljima. Zajednički kod je u
biblioteci `ikp_common`, a deo Studenta 1 u `ikp_student1`.

## Urađeni deo — Student 2

* `ikp_student2` — generički kružni bafer (`circular_buffer.h`), prijemni bafer
  (`inbound_buffer.h`), thread pool sa 3 radnika, tabela aktivnih upita sa agregacijom
  (`QueryTable`) i `AggregatorNode` (TC, TOZ, radnici, watchdog za rokove i objedinjeni
  Update).
* `aggregator` — izvršni program jednog agregatora.
* `data_destination` — izvršni program izbornog mesta. Odgovara na upite do zadatog
  vremena (presek) i samostalno šalje Update. Samostalan je jer `Transport` podržava
  samo agregatore.
* `student2_tests` — testovi bafera, pool-a i agregacije.
* `scripts/run_test.ps1` — pokreće celu mrežu i izvor (vidi dole).

Rokovi, pravila statusa, objedinjavanje Update poruka i odgovor izbornog mesta
opisani su u odeljku "Dopune iz implementacije" u [docs/INTERFACES.md](docs/INTERFACES.md).

## Pokretanje celog sistema

Prvo kompajliraj projekat (odeljak iznad), pa u korenu repoa:

### Pomoću skripte

```powershell
.\scripts\run_test.ps1
.\scripts\run_test.ps1 -Query "region 10 0 5" -Updates 50 -Interval 1 -Out izlaz.txt
```

Skripta pokreće 3 izborna mesta (101, 102, 201) i 4 agregatora (11, 10, 20, 1) iz
`config\example.topology`, sačeka 5 s, pokrene `data_source` i ispiše rezime
(broj odgovora, broj `update` poruka, prvi i poslednji odgovor, greške).
Parametri: `-Query` (opseg, cilj, presek i broj upita, podrazumevano `country 0 0 5`),
`-Updates` (broj izmena po izbornom mestu), `-Interval` (ms između izmena),
`-Out` (fajl za ceo izlaz izvora). Ako PowerShell odbije skriptu:
`powershell -ExecutionPolicy Bypass -File .\scripts\run_test.ps1`.

Napomene uz skriptu:

* Očekuje programe u `build\` (Ninja/MinGW build iz odeljka iznad). Za Visual Studio
  build programi su u `build-vs\Debug` i skripta ih ne nalazi.
* Na početku zaustavlja sve procese `aggregator` i `data_destination` na računaru
  (ostaci prethodnog pokretanja bi zauzimali iste portove).
* Čvorovi se sami gase kad izvor završi i zatvori vezu (gašenje se kaskadno prenosi niz
  stablo), pa se za svaki novi test mreža ponovo pokreće. Skripta to radi sama.

### Ručno

Svaki program u svom prozoru, redom od listova ka korenu, pa izvor:

```powershell
.\build\data_destination.exe config\example.topology 101 1000 1 50
.\build\data_destination.exe config\example.topology 102 2000 1 50
.\build\data_destination.exe config\example.topology 201 3000 1 50
.\build\aggregator.exe config\example.topology 11
.\build\aggregator.exe config\example.topology 10
.\build\aggregator.exe config\example.topology 20
.\build\aggregator.exe config\example.topology 1
.\build\data_source.exe 127.0.0.1 27001 country 0 0 5
```

* `data_destination TOPOLOGIJA ID UPISANI [INTERVAL_MS] [BROJ_UPDATE]` — ID izbornog mesta,
  broj upisanih birača, pauza između izmena i broj izmena (svaka povećava broj izašlih za 1).
* `aggregator TOPOLOGIJA ID [TAJMAUT_PO_NIVOU_MS]` — podrazumevano 1000 ms po nivou stabla.
* Zaustavljanje: Ctrl+C u prozoru programa.

## Pokretanje izvora

Kada agregator sluša na adresi korena:

```powershell
.\build\data_source.exe 127.0.0.1 27001 country 0 0 1
.\build\data_source.exe 127.0.0.1 27001 region 10 1794900000 1
.\build\data_source.exe 127.0.0.1 27001 station 101 0 10000 10000
```

Argumenti su IPv4, port, opseg, cilj, vremenski presek, broj uzastopnih upita i
opciono maksimalno čekanje odgovora u milisekundama. Izvor ispisuje i samostalne
Update poruke koje stignu od korena (`update=<senderId> ...`). Presek je Unix vreme u
sekundama, a 0 označava poslednje stanje. Za državu je cilj 0, za region je
`regionId`, a za izborno mesto `nodeId`. Izlaznost se računa iz ukupnih brojeva
upisanih i izašlih. Izvor prikazuje i status delimičnog ili neuspešnog rezultata.
Izvor koristi jednu TCP sesiju, jedinstven requestId unutar te sesije i jedan
aktivan upit istovremeno. Transport podržava više aktivnih ID-jeva.

## Povezivanje Studenta 1 i Studenta 2

Zajednički ugovor je u [docs/INTERFACES.md](docs/INTERFACES.md). Student 2 je povezao
svoj deo sa transportom Studenta 1 preko `AggregatorNode`.

Stablo se preporučeno pokreće od listova ka korenu, pa izvor. Roditelj pokrenut pre
deteta ponavlja povezivanje do isteka roka `connect_children` (podrazumevano 30 s). Svaki čvor učitava istu
topologiju. Aktivna topologija i veze su nepromenljive do gašenja procesa.
Posle prekida veze aplikacija završava sesiju i ponovo se pokreće uz novu
instancu transporta. Automatsko ponovno povezivanje nije deo ovog protokola.

## Poznata ograničenja

* Update poruke ne nose identitet izbornog mesta: svaki skok upisuje svoj `senderId`,
  pa izvor ispisuje samo čvor od kog Update stiže (koren).
* Presek je u sekundama, pa izmene u istoj sekundi dele isti presek.
* Jedan TS i jedan ograničen prijemni bafer služe oba smera. Izvor šalje upite jedan
  po jedan, pa veliki broj istovremenih upita nije testiran.
* Nalaz o zagušenju pri velikom broju objava i njegova ispravka (objedinjavanje Update
  poruka) opisani su u [docs/TEST_RESULTS.md](docs/TEST_RESULTS.md).

VS Profiler, UMDH, Performance Counters, PerfView/WinDbg i dva stress testa
dogovorena sa asistentom ostaju za proveru integrisanog projekta.
Rezultati testova su u [docs/TEST_RESULTS.md](docs/TEST_RESULTS.md).