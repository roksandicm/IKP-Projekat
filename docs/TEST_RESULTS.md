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

Preostalo pre odbrane: dva stress testa sa asistentom, VS Profiler, UMDH, Performance
Counters i PerfView/WinDbg, kao i MSVC build.
