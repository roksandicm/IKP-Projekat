### Funkcionalni testovi

Mreža: 3 izborna mesta (101: 1000, 102: 2000, 201: 3000 upisanih) i 4 agregatora,
pokretanje skriptom `scripts/run_test.ps1`. Svaka stanica objavi 50 izmena (pauza 1 ms).

| Upit | Očekivano | Dobijeno |
| --- | --- | --- |
| `country 0 0 5`, tri uzastopna pokretanja | 6000 upisanih, 150 izašlih, Ok | Prošao u sva tri pokretanja (0, 15 i 15 ms za 5 upita) |
| `region 10 0 3` (stanice 101 i 102) | 3000 / 100 | 3000 / 100, Ok |
| `region 20 0 3` (stanica 201) | 3000 / 50 | 3000 / 50, Ok |
| `station 101 0 3` | 1000 / 50 | 1000 / 50, Ok |
| `station 999 0 3` (nepostojeći cilj) | NotFound | status 2, 0 / 0 |

### Istorijski presek (`cutoff`)

Stanice objavljuju 300 izmena sa pauzom 50 ms, a upit se šalje oko 7 s posle starta.
Svaki red je zasebno pokretanje, pa se vrednosti mogu poređati samo po redosledu.

| Upit | Dobijeno |
| --- | --- |
| `country 0 <start+6 s> 1` | Ok, 6000 / 351 |
| `country 0 0 1` (poslednje stanje) | Ok, 6000 / 609 |
| `country 0 <start-100 s> 1` (pre prve objave) | Ok, 0 / 0 |
| `station 101 <start+6 s> 1` | Ok, 1000 / 93 |

Raniji presek vraća manji broj izašlih od poslednjeg stanja, a presek pre prve objave
vraća prazan rezultat (0 / 0).

### Tajmaut i delimičan odgovor

Merenje pre izmene od 22. decembra: posle gašenja procesa stanice 102 tri upita za državu vraćaju `status=1` (Partial),
4000 upisanih i 100 izašlih (stanice 101 i 201). Tri upita traju 6062 ms, oko 2 s po
upitu, što je rok čvora 10 (2 nivoa x 1000 ms). Izvorni rok od 10 s ne ističe.

### Veliko opterećenje

Potpun izlaz testa sa 10.000 upita i 10.000 objava po stanici (svih 10.000 odgovora)
nalazi se u `docs/test_veliki_update.txt`.

| Test | Rezultat |
| --- | --- |
| 10.000 upita za državu, bez objava | Prošao, 10.000 / 10.000 odgovora (Ok, 6000), 4344 i 4422 ms u dve serije |
| 10.000 upita + 10.000 objava po stanici (30.000 ukupno) | Prošao, svi odgovori Ok, 6000 / 6000 (100%), 4516 ms, izvor primi 1 objedinjeni Update |
| 10.000 upita + 300 objava po stanici (pauza 50 ms) | Prošao, 10.000 x Ok, izašli rastu 264 do 525, stiglo 44 Update poruke (262 do 520), 5047 ms |

### Nalaz testiranja: zagušenje pri velikom broju objava

Prva verzija agregatora je svaki Update prosleđivala dalje. Test sa 10.000 objava po stanici
nije završio ni posle 5 minuta. Merenje: broj Update poruka na izvoru stao je oko 2300,
upiti su vraćali `status=3` (Failed), a na kraju je od 7 procesa bio živ samo 1.
Zaključak (iz merenja, tačan ciklus čekanja nije instrumentisan): redovi i prijemni bafer su
se punili, radnici su ostajali blokirani na slanju, a posle isteka roka od 3 s veze su se
prekidale i mreža se rušila kaskadno.

Ispravka: agregator pamti poslednje stanje svakog deteta i najviše svakih 100 ms šalje
jedan Update sa zbirom (`handle_update` / `flush_update`). Radnici više ne blokiraju na
Update porukama. Posle ispravke isti test završava za oko 4,5 s sa svim odgovorima tačnim.
Update poruke su kumulativna stanja, pa je spajanje (poslednje stanje pobeđuje) ispravno.

### Provera posle izmena od 22. decembra 2026.

Izmene: koren opslužuje više izvora, HashMapa poslednjih stanja, redosled Update poruka,
trenutna obrada otkaza deteta i nova klasa `Station`. MinGW GCC 14.1.0, Debug.

| Provera | Rezultat |
| --- | --- |
| `ctest` (`student1`, `student2`, `integration`) | Prošao, bez upozorenja pri build-u |
| `integration` i `student2` ponovljeni 12 puta, `student1` 12 puta | Prošli svaki put |
| 7 procesa, četiri izvora zaredom: država, region 10, stanica 201, pa 10.000 upita | Tačno; 10.000 upita za 3203 ms |
| Ubijena stanica 102, pa 1.000 upita za državu | Svi odgovoreni za 296 ms ukupno, poslednji Partial 4000 / 100 (ranije oko 2 s po upitu) |
| Ctrl+Break u korenu | Svi preostali procesi završili sa kodom 0 |
| Nova mreža sa `once`: 8 malih i 4 velika pokretanja (8.000 upita + 9.000 objava) | Svi odgovori Ok, zbir u velikim tačan |
| 200 istovremenih upita (`integration`) | Svaki dobio tačan odgovor |
| Broj handle-ova posle tri ponovljena životna ciklusa stabla | 73 pre i 73 posle |

### Curenje memorije (CRT debug heap), 24. decembar 2026.

MSVC Visual Studio 2022, Debug x64. Provera (`_CrtSetDbgFlag` sa `_CRTDBG_LEAK_CHECK_DF`) je
dodata samo pri povezivanju probnog build-a, izvorni kod projekta nije menjan. Kontrolni
program sa namernim curenjem od 100 bajtova je ispravno prijavljen.

| Provera | Neoslobođeni blokovi |
| --- | --- |
| Mreža sa `once`: 5.000 upita + 60.000 objava, svih 7 čvorova i izvor | 0 |
| Četiri izvora zaredom (8.000 upita) + 60.000 objava, ubijena stanica 102, Ctrl+Break u korenu | 0 (ubijena stanica ne daje izveštaj) |
| `student1_tests`, `student2_tests`, `integration_tests` | 0, svi testovi prošli |

Ova provera vidi samo CRT heap (`new`/`malloc`) i samo pri završetku procesa.

### UMDH, 24. decembar 2026.

UMDH 10.0.26100, MSVC RelWithDebInfo x64, simboli za `ntdll.dll` sa Microsoft servera. Snimak 0:
posle 60.000 objava i 10.000 upita. Snimak 1: posle još 10.000. Snimak 2: posle još 20.000 upita.

| Proces | Snimak 0 -> 1 | Snimak 1 -> 2 |
| --- | --- | --- |
| Agregatori 1 i 10 | +48 B | 0 B |
| Agregatori 20 i 11 | +32 B | 0 B |
| Stanice 101, 102 i 201 | +32 B | 0 B |
| Kontrola: 1.000 namernih curenja od 100 B | +104.096 B, 1.001 alokacija | - |

Izveštaji su u [umdh/](umdh/README.md).
Rast ne zavisi od broja upita. Stack trace nije snimljen, pa poreklo početnih 32 do 48 B nije
utvrđeno. Bez simbola za `ntdll.dll` UMDH ne vidi ni kontrolno curenje, pa takav rezultat ne važi.

### Dva stress testa i Performance Counters, 24. decembar 2026.

`scripts/stress_test.ps1`, MSVC Release x64, tri ponavljanja. Brojači su zbir za sve agregatore,
uzorak na svaku sekundu; CPU 100% = jedno logičko jezgro (od 12).

| Veličina | `flood`: 3 stanice, 4.500.000 objava, 15.000 upita | `failure`: 40 stanica, 4 regiona, 20.000 upita, ubijeno 8 stanica |
| --- | --- | --- |
| Vreme (s) | 23,0 / 25,0 / 22,0 | 16,1 / 10,3 / 10,4 |
| Odgovori | 15.000 Ok | 2.093 / 5.810 / 5.299 Ok, ostali Partial |
| Konačan zbir | 4.500.000, tačan | 32.000, tačan za 32 preostale stanice |
| Prosečan CPU | 384 / 313 / 405% | 192 / 309 / 313% |
| Privatna memorija (KB) | 5412 do 5556 | 6668 do 6940 |
| Handle-ovi tokom upita | 314 | 429 (415 u jednom uzorku pri gašenju) |
| Preostali procesi | svi završili sa kodom 0 | svi završili sa kodom 0 |

Provera skripte: kad se test prekine pre kraja objava (200 upita), konačan zbir se prijavi kao FAIL.

### CPU profil i WinDbg, 24. decembar 2026.

MSVC RelWithDebInfo x64, koren mreže sa 4 agregatora i 3 stanice. Profil: `VSDiagnostics.exe`
(kolektor VS 2022 profajlera, CPU Usage). Zauzeće po nitima mereno je posebno, po tri puta;
100% = jedno logičko jezgro.

| Nit korena | 15.000 uzastopnih upita | 60.000 upita, 64 istovremena |
| --- | --- | --- |
| TS | 14 do 18% | 78 do 82% |
| TC | 6 do 7% | 32 do 35% |
| TOZ | 6 do 8% | 27 do 33% |
| TP | 3 do 4% | 14 do 17% |
| Svaki radnik | 1 do 4% | 7 do 12% |

* Propusnost sa 64 istovremena upita: 16.744 do 17.416 upita u sekundi. Najbliži zasićenju je TS.
  `Transport::send_loop` troši 43% CPU vremena korena, skoro sve u `send`.
* Naš kod troši oko 3% CPU vremena agregatora; ostalo su jezgro, mrežni sloj i sistemske biblioteke.
* `cdb` (`~*kc`, `!runaway`, `!locks`): sve niti čekaju ili rade na očekivanom mestu, nema zauzetih
  kritičnih sekcija. Posle `qd` svih 20.000 upita završeno, svi procesi izašli sa kodom 0.

### Poznata ograničenja

* Pri prvom pokretanju `country 0 0 5` jednom je viđen Partial (5000 upisanih, oko 10 s).
  Nije se ponovio u kasnijim pokretanjima. Uzrok nije potvrđen (verovatno zaostali procesi
  iz prethodnih ručnih pokretanja na istim portovima).
* Update poruke ne nose identitet stanice: svaki skok upisuje svoj senderId, pa izvor
  ispisuje `update=1` (koren).
* Presek koristi Unix sekunde. Izmene u istoj sekundi dele isti presek.
* `Transport` ne podržava stanice (`start` zahteva agregator), pa je `data_destination`
  samostalan program.
* Jedan TS i jedan ograničen prijemni bafer služe oba smera. Testirano je 200 istovremenih
  upita, ali ne i hiljade.

