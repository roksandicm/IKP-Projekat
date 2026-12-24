# UMDH izveštaj

Poređenja snimaka heap-a za svih 7 procesa mreže (24. decembar 2026, UMDH 10.0.26100,
MSVC RelWithDebInfo x64).

* Snimak 0: posle 60.000 objava i 10.000 upita
* Snimak 1: posle još 10.000 upita
* Snimak 2: posle još 20.000 upita

| Proces | Snimak 0-1 | Snimak 1-2 |
| --- | --- | --- |
| `agregator_1`, `agregator_10` | +48 B | 0 B |
| `agregator_20`, `agregator_11` | +32 B | 0 B |
| `stanica_101`, `stanica_102`, `stanica_201` | +32 B | 0 B |
| `kontrola_namerno_curenje` (1.000 curenja od 100 B) | +104.096 B | - |

Rast ne zavisi od broja upita. Kontrolni program potvrđuje da UMDH u ovom okruženju vidi curenje.

Mesta alokacije (stack trace) nisu snimana, pa u fajlovima piše `BackTrace0`. Poreklo početnih
32 do 48 B zato nije utvrđeno. U fajlovima su skraćene putanje na disku; brojevi nisu menjani.

## Ponavljanje merenja

UMDH traži simbole za `ntdll.dll`; bez njih ne vidi alokacije. PID je broj procesa agregatora.

```powershell
$env:_NT_SYMBOL_PATH = "srv*C:\symbols*https://msdl.microsoft.com/download/symbols"
$umdh = "C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\umdh.exe"
& $umdh -p:PID -f:pre.txt
# pustiti upite, npr. data_source 127.0.0.1 27001 country 0 0 10000
& $umdh -p:PID -f:posle.txt
& $umdh -d pre.txt posle.txt -f:razlika.txt
```
