# TS-001.B–L: Implementierungsstand und Ausführungsablauf

Diese Dokumentation beschreibt die implementierte native Architektur. TS-001.A war bereits vorhanden; B bis L ergänzen Verfügbarkeit, historische Zustände und Zeitreihenoperationen. Die bestehenden numerischen Exceptions bleiben ausdrücklich erhalten.

## 1. Roadmap und aktueller Status

| Ticket | Implementiert | Zuständigkeit |
|---|---|---|
| A | Ja, zuvor | Expliziter `GraphRuntimeState`, `ParameterSet`, eigener Ergebnisbuffer pro Lauf |
| B | Ja | Separate Verfügbarkeit, Weitergabe durch bestehende Nodes, HOLD bei unverfügbaren Outputs |
| C | Ja | `RingBuffer<T>` mit fester Kapazität und chronologischer Iteration |
| D | Ja | `LagConfig`, `LagState`, `update(LagState&, Observation)` |
| E | Ja | Symbolischer `TimeSeriesNode`, Config-Variant und Graphbau-Methoden |
| F | Ja | Spezifische kompilierte Nodes und typisiertes `TimeSeriesStateLayout` |
| G | Ja | Typprüfung, Spezialisierung und deterministische Zustandsindizes im bestehenden Compiler |
| H | Ja | `TimeSeriesRuntimeState` mit unabhängigen Lag-, SMA- und RollingStd-Pools |
| I | Ja | Direkte Auswertung im vorhandenen `CompiledNode`-Visitor und Zeitfolgeprüfung |
| J | Ja | Inkrementeller SMA mit vollständigen gültigen Fenstern und Aggregate-Recovery |
| K | Ja | Rolling Standard Deviation mit `ddof`, zentrierten Momenten und Recovery |
| L | Ja | Konservative Historienanforderungen je Node und für den vollständigen Output |
| M.1 | Ja | Native Expression-/Ownership-Schicht, GraphBuilder, Operatoren und Where |
| M.2 | Ja | Expression-Funktionen für Lag, SMA, RollingStd und Returns |
| N.1 | Ja | Optionales pybind11-Modul, native Expression-Bindings, Ownership, Literale und Typ-Stubs |
| N.2 | Ja | Funktionale Python-Zeitreihen-API und Method-Chaining |
| N.3 | Ja | Output-Definition, Kompilierung, Daten, Signale und native Ausführung mit GIL-Freigabe |
| O.1 | Ja | Eigenständige native MeanReversionStrategy ohne Graph/DSL, analog zur nativen SMA-Strategie |
| O.2 | Ja | In Python ausgeführte Vergleiche nativer Mean-Reversion-/SMA-Policies mit Python-Graphen auf synthetischen und echten Yahoo-Daten |
| P.1 | Ja | Gemessene Kernel-, Graph-, Initialisierungs-, Speicher- und Backtest-Benchmarks mit Yahoo-Daten 2016–2025 |
| P.2 | Offen | Gleichzeitige unabhängige Runtimes und Parallelitätsmessungen |

EMA, dynamische Fenstergrößen, generische Kernel-Registries und Compileroptimierungen gehören nicht zu B–L.

## 2. Die Komponenten und ihr Zweck

| Komponente | Inhalt | Warum sie existiert |
|---|---|---|
| `TimeSeriesConfig` | `LagConfig`, `SMAConfig`, `RollingStdConfig` | Fachliche Konfiguration beim Graphbau |
| `TimeSeriesNode` | Eingabe-IDs und Config-Variant | Gemeinsame symbolische Darstellung |
| `CompiledLagNode` | Eine feste Eingabe und Lag-Poolindex | Vorbereiteter Zugriff ohne Config-Dispatch pro Bar |
| `CompiledSMANode` | Eine feste Eingabe und SMA-Poolindex | Direkte Zuordnung zum SMA-Zustand |
| `CompiledRollingStdNode` | Eine feste Eingabe und RollingStd-Poolindex | Direkte Zuordnung zum Varianzzustand |
| `TimeSeriesStateLayout` | Typisierte Konfigurationsvektoren | Unveränderlicher Bauplan für Laufzeitzustände |
| `CompiledStrategyGraph` | Nodes, Typen, Instrumentzuordnung, Output, Layout, Historienanforderungen | Gemeinsam nutzbarer, lesend zugänglicher Ausführungsplan |
| `GraphRuntimeState` | Planbesitz, Parameter, Werte, Verfügbarkeit, Historien, Zeitfolge, Fehlerstatus | Sämtliche veränderlichen Daten eines Laufs |
| `TimeSeriesRuntimeState` | Drei typisierte Zustandspools | Kapselt die operationsspezifischen Historien |
| `GraphEvaluator` | Kein eigener Zustand | Liest den Plan aus der Runtime; der flache Visitor delegiert an spezifische `evaluate_<node>`-Methoden |
| `GraphStrategy` | Evaluator, Runtime und zuletzt emittiertes Target | Übersetzt gültige Ergebnisse in `StrategyDecision` |
| `BacktestEngine` | Generische Portfolio-, Order- und Ausführungslogik | Verarbeitet weiterhin jede `StrategyPolicy` ohne Graph-Sonderpfad |

Es gibt keinen generischen `CompiledTimeSeriesNode`, keinen verschachtelten kompilierten Operationsvariant und keine Funktionszeigertabelle. Die konkreten kompilierten Typen wählen die überladenen freien `update()`-Funktionen bereits beim Übersetzen des C++-Visitors aus.

## 3. Phase 1: Strategiegraph bauen

Der Aufrufer erzeugt `StrategyGraph` und fügt Quellen und Berechnungen hinzu. Beispielsweise:

```cpp
StrategyGraph graph;
const auto price = graph.add(MarketDataNode{
    InstrumentId{"AAPL"}, MarketDataField::CLOSE
});
const auto previous = graph.lag(price, 1);
const auto mean = graph.sma(price, 20);
const auto volatility = graph.rollingStd(price, 20, 1);
```

`lag()`, `sma()` und `rollingStd()` sind lesbare Builder-Methoden auf NodeId-Ebene. Sie ersetzen keine spätere Expression-DSL. Alle delegieren an:

```cpp
graph.timeSeries(inputs, config)
```

Diese Methode erstellt einen `TimeSeriesNode` und ruft `StrategyGraph::add()` auf. `add()` prüft vor jeder Änderung:

1. Genau eine Eingabe für die aktuellen Operationen.
2. Existierende Eingabe-IDs; dadurch bleibt die Einfügereihenfolge topologisch.
3. Lag: `periods > 0`.
4. SMA: `window > 0`.
5. RollingStd: `window > 0` und `ddof < window`.

Fehler verändern weder den Graphen noch die nächste NodeId. Das ist ausschließlich symbolischer Aufbau: noch keine Ringbuffer, historischen Werte oder numerischen Updates.

## 4. Phase 2: Einmal kompilieren

Nach der Output-Definition:

```cpp
const auto plan = std::make_shared<const CompiledStrategyGraph>(
    GraphCompiler::compile(graph, universe)
);
```

`compile()` führt zuerst `analyzeTypes()` aus. Alle Zeitreihenoperationen akzeptieren numerische Eingaben und liefern `DOUBLE`. `INT64` wird beim Lesen in die numerischen Kernels konvertiert; dabei ist die übliche Rundung nach double möglich. BOOL ist als Zeitreiheneingabe ausgeschlossen. Die Typregeln der übrigen Nodes bleiben erhalten.

Danach verarbeitet der Compiler alle Nodes in Einfügereihenfolge:

- Marktdateninstrumente werden zu `InstrumentIndex` aufgelöst.
- `timeSeriesHistory()` berechnet den Historienbedarf.
- `compileTimeSeries()` besucht den symbolischen Config-Variant.
- Die Konfiguration wird an den passenden Layout-Pool angehängt.
- Dessen vorherige Größe wird zum Zustandsindex.
- Ein spezifischer kompilierter Node wird direkt in den vorhandenen `CompiledNode`-Variant geschrieben.

Beispiel:

```text
Symbolisch:  TimeSeriesNode{ {Node 4}, SMAConfig{20} }
Kompiliert:  CompiledSMANode{ Node 4, state_index = 0 }
Layout:      sma_states[0] = SMAConfig{20}
```

Der kompilierte Node benötigt die Fenstergröße nicht selbst; sie wird beim Erzeugen des Laufzeitzustands in die Bufferkapazität übersetzt. Lag-Index 0 und SMA-Index 0 dürfen gleichzeitig existieren: Indizes gelten jeweils innerhalb ihres typisierten Pools.

`validate(config)` wird auch beim Kompilieren und bei direkter Zustandserzeugung verwendet. Dadurch funktionieren die numerischen Kernels unabhängig vom Graph-Builder sicher. Es gibt keine Konfigurationsprüfung innerhalb der normalen Graph-Auswertung.

Bei dieser Phase entstehen Konfigurationsvektoren, aber noch keine historischen Ringbuffer. Output-Zuordnung, vollständige Universumsabdeckung und bestehende Instrumentvalidierung bleiben erhalten.

### Historienanforderungen

| Operation | Vorhergehende Beobachtungen unter vollständigen, numerisch gültigen Eingaben |
|---|---|
| Constant, Parameter, MarketData | 0 |
| Gewöhnliche Operation | Maximum der Eingabeanforderungen |
| Lag(p) | Eingangshistorie + p |
| SMA(w), RollingStd(w) | Eingangshistorie + w − 1 |
| Where | Maximum aus Bedingung und beiden Zweigen |

Die Addition ist gegen size_t-Überlauf geprüft. `requiredHistory()` liefert einen Eintrag je Node. `outputRequiredHistory()` liefert das Maximum aller Targets und einer vorhandenen Emissionsbedingung.

Beispiel: Price 0 → Lag(1) 1 → Returns 1 → RollingStd(20) 20 → SMA(5) 24.

Diese Angaben sind konservative Metadaten. Sie ersetzen keine Laufzeitverfügbarkeit und dürfen nicht dazu verwendet werden, die ersten Bars zu überspringen: Historien müssen bereits während des Warm-ups fortgeschrieben werden. Where kann wegen der ausgewählten-Zweig-Regel früher verfügbar sein als die konservative Schätzung.

## 5. Phase 3: Einmal pro unabhängigem Lauf initialisieren

```cpp
GraphStrategy strategy{plan, overrides};
```

Die Konstruktion erfolgt in dieser Reihenfolge:

1. `GraphStrategy` übernimmt den gemeinsam besessenen, unveränderlichen Plan.
2. `GraphEvaluator{}` wird ohne Planbindung und ohne eigenen Zustand erzeugt.
3. `GraphRuntimeState(plan, overrides)` wird erzeugt.
4. Dessen `ParameterSet` kopiert Defaultwerte und validiert benannte Overrides.
5. Der Verfügbarkeitsbuffer wird mit einem ungültigen Eintrag pro Node erzeugt.
6. `TimeSeriesRuntimeState(plan->stateLayout())` reserviert die typisierten Pools.
7. Für jeden Layout-Eintrag entsteht ein `LagState`, `SMAState` oder `RollingStdState` mit eigenem Ringbuffer.
8. Der Ergebnisbuffer wird mit typgerechten Nullwerten dimensioniert. Diese Werte sind noch nicht verfügbar.
9. Der letzte Bar-Index ist leer, der Fehlerstatus ist false und das letzte emittierte Target ist leer.

Auch SMA(1) und RollingStd(1, ddof=0) erhalten in dieser ersten Implementierung einen typisierten Zustand: Ihr Ergebnis ist ab der ersten verfügbaren Eingabe gültig, die Zeitfolgeprüfung gilt dennoch.

Das geschieht vor dem ersten numerischen Schleifendurchlauf. Jeder Runtime-Zustand besitzt seine Buffer und Parameter selbst. Die Runtime hält ihren Plan am Leben. Der Evaluator liest diesen Plan bei jedem Aufruf aus der Runtime; derselbe Evaluator kann daher auch unterschiedliche kompilierte Graphen auswerten.

Die Konfigurationswerte werden nicht pro Bar neu aufgelöst. Die Poolgrößen und Ringbufferkapazitäten bleiben unverändert.

## 6. Phase 4: Pro Bar auswerten

`BacktestEngine::run()` erzeugt seine eigene Account-, Order- und Logging-Infrastruktur. Den GraphRuntimeState erzeugt die Engine nicht: Sie kennt nur die StrategyPolicy. Am jeweiligen Close ruft sie auf:

```cpp
strategy.onBar(StrategyContext{market_data, bar});
```

Der `StrategyContext` ist eine kurzlebige Sicht auf die aktuellen und vorhergehenden Daten. Er besitzt weder die Marktdaten noch die Indikatorhistorien.

### GraphStrategy → GraphEvaluator

`GraphStrategy::onBar()` ruft genau einmal auf:

```cpp
evaluator.evaluate(context, runtime);
```

Der Evaluator:

1. Markiert alle aktuellen Ergebnisse als unverfügbar.
2. Liest den unveränderlichen Plan aus der übergebenen Runtime.
3. Prüft, ob die Runtime nach einem früheren Fehler gesperrt ist.
4. Prüft für zustandsbehaftete Pläne die unmittelbar aufeinanderfolgenden Bar-Indizes.
5. Prüft Instrumentanzahl und -reihenfolge des Kontexts.
6. Besucht jeden kompilierten Node genau einmal in topologischer Reihenfolge. Jeder Visitor-Zweig ruft die zugehörige private `evaluate_<node>`-Methode auf. Diese Methoden sind statisch, da sie keinen Evaluator-Zustand benötigen. Nur gemeinsam verwendete Hilfsfunktionen für numerische Konvertierung, Finite-Prüfung und Fehlerkontext bleiben im anonymen Namespace.
7. Speichert nach erfolgreicher Berechnung Wert und Verfügbarkeit.
8. Speichert nach vollständigem Erfolg den aktuellen Bar-Index.
9. Liefert eine Sicht auf den Ergebnisbuffer.

Die erste Auswertung darf an einem beliebigen Index beginnen; dort beginnt auch der Warm-up. Zustandslose Graphen behalten ihr bisheriges Verhalten. Zeitfolge bedeutet benachbarte Datenindizes, nicht zwingend aufeinanderfolgende Kalendertage.

### Der direkte numerische Aufruf

Ein `CompiledSMANode` bestimmt beispielsweise bereits den Overload und Pool:

```cpp
update(runtime.time_series.sma_states[node.state_index], input);
```

Intern wird `readObservation()` für den Eingang verwendet. Die Funktion liefert nullopt, wenn dieser unverfügbar ist, und liest dann keinen veralteten Zahlenwert. Gültige Integer-Eingaben werden nach double konvertiert. `writeObservation()` schreibt ausschließlich in DOUBLE-Ergebnisplätze und aktualisiert deren Verfügbarkeit; die Graph-Auswertung schreibt ihre optionalen ScalarValue-Ergebnisse und Flags direkt.

Der bestehende Visitor ruft den passenden Kernel direkt auf. Eine kleine Fehlerkontext-Hilfsfunktion ergänzt bei Kernel-Exceptions die Node-ID; sie enthält keinen zweiten Operationsdispatch.

Auch bei unverfügbarem Eingang wird eine Zeitreihenoperation aufgerufen. Lag kann dadurch einen gültigen alten Wert zurückgeben, obwohl der aktuelle Eingang fehlt.

### Regeln für andere Nodes

Arithmetik, Vergleich und boolesche Operationen benötigen verfügbare Eingaben. And/Or verwenden zunächst strikte Verfügbarkeitsweitergabe. Where benötigt die verfügbare Bedingung und den ausgewählten verfügbaren Zweig. Alle Nodes werden dennoch besucht, auch ungenutzte und in ungewählten Zweigen liegende Zeitreihenoperationen.

Ein gültiger Wert 0 bleibt verfügbar. Ein unverfügbarer Bufferplatz darf einen alten Wert enthalten, den nachgelagerte Nodes wegen des Flags nicht lesen dürfen.

## 7. Was die einzelnen update()-Funktionen tun

### Lag

`update(LagState&, input)` liest bei vollem Buffer den ältesten Eintrag, bevor es den aktuellen Eingang einfügt. Jeder Aufruf belegt genau einen Platz, auch mit nullopt. Die ersten p Aufrufe liefern keinen Wert.

```text
Input: 100, ungültig, 105, 103
Lag 1:   –,      100,   –, 105
```

### SMA

Beim Entfernen beziehungsweise Einfügen gültiger Beobachtungen werden Summe und Anzahl angepasst. Ungültige Beobachtungen bleiben als Plätze im Fenster erhalten und tragen nicht zur Summe bei. Nur ein voller Buffer mit ausschließlich gültigen Einträgen liefert einen Mittelwert.

Ein fehlender Wert komprimiert die Zeit nicht und leert den Buffer nicht pauschal. Verfügbarkeit kehrt zurück, sobald er das Fenster verlassen hat.

### Rolling Standard Deviation

Der Kernel entfernt den ältesten gültigen Beitrag und fügt den neuen mit inkrementellen zentralen Momenten hinzu. Mittelwert und M2 werden relativ zu einem Ursprung geführt, damit große absolute Niveaus bei kleinen Schwankungen nicht unnötig Präzision verlieren. Die internen Aggregate verwenden long double; dessen Genauigkeit ist plattformabhängig.

Bei vollem gültigem Fenster gilt:

```text
variance = M2 / (valid_count − ddof)
standard_deviation = sqrt(variance)
```

Ein konstantes Fenster liefert gültige Standardabweichung 0. Kleine negative M2-Abweichungen werden bis zu `64 * epsilon(long double) * max(1, abs(previous_M2))` als Rundungsfehler auf 0 gesetzt. Wesentlich negative oder nicht endliche Aggregate lösen eine offsetbasierte Zwei-Pass-Neuberechnung aus dem Buffer aus.

### Recovery und Kosten

SMA und RollingStd rebasieren ihre Aggregate zusätzlich nach `max(window,4096)` Updates. Das kontrolliert langfristigen Drift ohne temporäre Buffer. Gewöhnliche Updates kosten O(1); Recovery/Rebase kostet O(window). Mit diesem Intervall bleibt die periodische Rebase-Arbeit amortisiert O(1). Falls Recovery keinen darstellbaren Zustand beziehungsweise Ergebniswert herstellen kann, wird weiterhin eine Exception geworfen.

## 8. Phase 5: Output lesen und Orders erzeugen

Nach erfolgreicher Auswertung prüft `GraphStrategy`:

1. Eine unverfügbare Emissionsbedingung ergibt HOLD.
2. Eine gültige falsche Bedingung ergibt weiterhin HOLD.
3. Ein unverfügbarer benötigter Target-Wert unterdrückt das gesamte Signal.
4. Gültige Ergebnisse werden nach double konvertiert und in Universumsreihenfolge in Gewichte oder absolute Mengen übernommen.
5. EVERY_BAR und ON_CHANGE behalten ihre bisherige Bedeutung.
6. Nur ein tatsächlich emittiertes Target aktualisiert den letzten Emissionszustand.

Output-Lesen verändert keine Historie. Unverfügbarkeit führt nicht zur Liquidation; ein gültiges vollständiges Nulltarget bedeutet weiterhin FLATTEN.

Die Engine übergibt ein Target an den vorhandenen OrderGenerator. Neue Orders werden mit der aktuellen Bar gestempelt und können frühestens am nächsten Open ausgeführt werden. Am letzten verfügbaren Close erzeugte Orders haben ohne weitere Bar keinen Ausführungspreis.

## 9. Fehlervertrag: aktuelle Exceptions bleiben erhalten

Warm-up und fehlende Beobachtungen sind unverfügbare Ergebnisse. Numerische Fehler bleiben davon getrennt:

- Division durch null: domain_error.
- Nicht endliche Marktdaten beziehungsweise direkte Kernel-Eingaben: domain_error.
- Integerüberlauf, nicht endliche Rechenergebnisse oder gescheiterte Aggregate-Recovery: overflow_error.
- Ungültige Konfiguration, Typen, Planzuordnung oder Zeitfolge: entsprechende Exceptions vor beziehungsweise während der Vorbereitung/Prüfung.

Nach einer Exception sind alle Ergebnisflags ungültig. Bei zustandslosen Graphen bleibt die bisherige Wiederverwendung möglich. Hat die Auswertung eines zustandsbehafteten Graphen begonnen, wird die Runtime gesperrt: update() hat Historien möglicherweise bereits verändert. Fortsetzung oder Wiederholung desselben Schritts wird dann mit logic_error abgewiesen; ein neuer Lauf benötigt eine frische Runtime beziehungsweise GraphStrategy. Fehler in der vorgeschalteten Kontext- oder Zeitfolgeprüfung verändern keine Historie und sperren die Runtime nicht.

Es gibt keine transaktionale Rücknahme historischer Updates. Das entspricht dem Engine-Vertrag, fehlgeschlagene Läufe zu verwerfen. Ein bisher emittiertes Target wird bei einer geworfenen Exception nicht verändert.

Wichtig für spätere Z-Scores: Standardabweichung 0 ist gültig; eine direkte Division durch diesen Wert wirft weiterhin. Falls das Strategie-Signal stattdessen HOLD sein soll, muss der Graph vor der Division einen sicheren Ersatznenner mit Where wählen und die Ausgabe über `std > 0` sperren. Ein Where um eine bereits fehlerhafte Division verhindert deren eager-Auswertung nicht. Ein Regressionstest deckt beide Fälle ab.

## 10. Lebensdauer und Wiederverwendung

- Graphdefinition und Compiler werden nur zur Vorbereitung benötigt.
- Ein kompilierter Plan kann viele unabhängige Läufe bedienen.
- Jeder Lauf verwendet eine frische GraphStrategy oder eine eigene GraphRuntimeState-Instanz.
- Alle Bars eines Laufs verwenden dieselben historischen Zustände.
- Ein Ergebnis-Span verweist auf den Runtime-Buffer und wird beim nächsten Aufruf überschrieben.
- Nach einem Lauf bleiben die Zustände im Strategieobjekt erhalten, bis dieses zerstört wird. Es gibt keine automatische Reset-API.
- Die Engine erzeugt Account und Orders pro run() neu, setzt aber ein caller-owned Strategieobjekt nicht zurück.
- `ParameterSet` und Historienspeicher werden nicht zwischen unabhängigen Runtime-Instanzen geteilt.
- Für parallele Aufrufe werden getrennte Runtimes benötigt. Parallelitätsinfrastruktur und Benchmarks sind Teil späterer Tickets.

## 11. Dateien und Verantwortlichkeiten

| Pfad | Zuständigkeit |
|---|---|
| `src/strategy/graph/nodes.hpp` | Symbolischer TimeSeriesNode |
| `src/strategy/graph/compiled_nodes.hpp` | Konkrete kompilierte Zeitreihen-Nodes |
| `src/strategy/graph/time_series/compilation.*` | Setup-Hilfsfunktionen, Config-Dispatch und Historienberechnung |
| `src/strategy/graph/time_series/time_series_config.hpp` | Fachliche Konfigurationen |
| `src/strategy/graph/time_series/ring_buffer.hpp` | Generischer fester Speicher |
| `src/strategy/graph/time_series/lag.*` | Lag-Zustand, Validierung und Kernel |
| `src/strategy/graph/time_series/sma.*` | SMA-Zustand, Validierung und Kernel |
| `src/strategy/graph/time_series/rolling_std.*` | Varianzzustand, Validierung und Kernel |
| `src/strategy/graph/time_series/time_series_state_layout.hpp` | Unveränderlicher Initialisierungsbauplan |
| `src/strategy/graph/time_series/time_series_runtime_state.*` | Instanziierung der typisierten Pools |
| `src/strategy/graph/scalar_value.hpp` | ScalarValue und Observation (`std::optional<double>`) |
| `src/strategy/graph/graph_runtime_state.*` | Planbindung, Parameter, Buffer, Verfügbarkeit, Laufstatus und numerische Lese-/Schreibfunktionen |
| `src/strategy/graph/graph_evaluator.cpp` | Einziger Graph-Visitor und Fehlervertrag |
| `src/strategy/graph_strategy.cpp` | Output- und Emissionslogik |

## 12. Validierung und Grenzen

Verifiziert für diese Erweiterung: 715 CTest-Prüfungen bestanden (714 GoogleTest-Fälle und der separate Allokationscheck). Die 44 neuen Ringbuffer-, Kernel-, Graph- und Integrationstests bestehen zusätzlich unter UndefinedBehaviorSanitizer. Die neuen öffentlichen Header wurden einzeln auf Kompilierbarkeit geprüft.

Die neuen Tests prüfen Ringbuffer-Wraparound, Missing-Observations, numerische Referenzen, große Offsets, lange Reihen, Recovery, Compiler-Layouts, Historienüberlauf, Warm-up, Ausgabeunterdrückung, Wiederverwendung und Engine-Integration. Die bestehende native SMA-Strategie und ihr Graph-Gegenstück erzeugen dieselben Entscheidungen, Fills und Equity-Werte auf einem deterministischen Datensatz.

Der separate CTest `TimeSeriesAllocationCheck` zählt operator-new-Allokationen während 10.000 erfolgreichen Auswertungen eines vorbereiteten Lag/SMA/RollingStd-Graphen. Er prüft den Evaluatorpfad einschließlich periodischer Rebase, nicht die gesamte Engine, Target-Vektoren oder Ergebnislogs. Dies ist ein Allokations-Regressionscheck, kein Durchsatzbenchmark.

`HistoricalMarketData` verlangt weiterhin endliche, vollständige OHLCV-Daten. Missing-Observation-Tests verwenden direkte Observation-Kernels und durch Warm-up/Where entstehende unverfügbare Graphwerte. Fehlende Ausführungspreise, asynchrone Kalender und Datenprovider sind nicht implementiert.

Die native/Python-DSL, Ausführungsschnittstelle und Mean-Reversion-Referenzen sind implementiert. P.1 liefert gemessene Release-Benchmarks auf zehn Kalenderjahren täglicher Yahoo-Finance-Daten. Als Nächstes bleibt P.2 für gleichzeitige Runtime-Auswertung und Parallelitätsmessungen. EMA bleibt außerhalb dieses Epics.


## TS-001.M.1: Native Expression-DSL

`strategy::dsl::GraphBuilder` erzeugt einen gemeinsamen `detail::GraphBuildState` mit einem bestehenden `StrategyGraph`. Jeder `Expression`-Handle hält diesen Zustand und seine graphlokale `NodeId`. Der Zustand enthält keine Expressions und bildet deshalb keinen Ownership-Zyklus. Expressions bleiben nach Zerstörung oder Verschieben des ursprünglichen Builders verwendbar. Builder sind nicht kopierbar; Kopien einer Expression referenzieren denselben Node.

`constant`, `parameter` und `close` legen bestehende symbolische Nodes an. Die freien Operatoren für Arithmetik, Vergleiche, boolesche Verknüpfungen und `where` erzeugen weitere Nodes. `detail::ExpressionAccess` bündelt den privaten Zugriff, die Graphidentitätsprüfung und das Hinzufügen von Nodes. Unterschiedliche Bauzustände werden vor der Mutation abgelehnt. `where` prüft alle beteiligten Expressions, bevor skalare Zweige als Konstanten angelegt werden.

Der kleine `detail::ScalarLiteral`-Adapter normalisiert bool, vorzeichenbehaftete Integer bis 64 Bit sowie float/double. Nur sein typabhängiger Konstruktor ist als Template im Header implementiert; die Operatorimplementierungen liegen in `expression.cpp`. Unsigned Integer und long double gehören zunächst nicht zur Literal-API.

`graph()` erlaubt den bisherigen Weg für Output-Definition und Kompilierung. Diese Referenz ist geliehen; der Graph darf bei bestehenden Handles nicht ersetzt oder herausbewegt werden. Der Bauzustand ist nicht für konkurrierende Mutationen ausgelegt. Der Compiler kopiert seine unveränderliche Planrepräsentation weiterhin unabhängig vom Builder. Es entstehen beim Graphbau weder Runtime-Zustände noch numerische Ergebnisse. `Expression` besitzt keine implizite bool-Konvertierung. Typfehler bleiben Compilerfehler und numerische Fehler bleiben Evaluator-Exceptions.

Zehn neue Tests decken Quellnodes, Literaltypen, sämtliche binären Operatoren mit Literalen auf beiden Seiten, Where-Varianten, graphübergreifende Ablehnung ohne Mutation, Lebensdauer nach Builder-Zerstörung, Node-Reallokation, Builder-Moves, verzögerte Fehler und die Äquivalenz zu einem manuell erzeugten Graphen ab.


## TS-001.M.2: Zeitreihenfunktionen der nativen DSL

`strategy/dsl/time_series.hpp` deklariert die freien Funktionen `lag(input, periods = 1)`, `sma(input, window)`, `rollingStd(input, window, ddof = 0)` und `returns(input, periods = 1)`. Alle Implementierungen liegen in `time_series.cpp`.

Die ersten drei Funktionen delegieren über einen gemeinsamen `makeTimeSeries`-Helper an `detail::ExpressionAccess::timeSeries`. Der interne Zugriff ist nun in `expression_access.hpp` deklariert; seine Implementierungen bleiben in `expression.cpp`. Der Helper liest den gemeinsamen Bauzustand des Eingangs, ruft dessen `StrategyGraph::timeSeries` auf und erzeugt erst nach erfolgreicher Einfügung einen neuen Expression-Handle. Bestehende Konfigurationsvalidierung, Graphzugehörigkeit und Ownership werden wiederverwendet. Es entstehen keine kompilierten Nodes oder historischen Zustände beim DSL-Aufruf.

`returns` setzt `input / lag(input, periods) - 1.0` zusammen. Ein ungültiger Lag-Zeitraum wird vor jeder Mutation abgelehnt. Der Compiler berechnet Historienanforderungen und spezialisierte Zustandsindizes wie bisher. Die Runtime propagiert Warm-up und fehlende Beobachtungen unverändert. Ein gültiger historischer Null-Divisor wirft weiterhin `std::domain_error`; der betroffene zustandsbehaftete Lauf wird gesperrt.

Neun zusätzliche Tests prüfen Configs und Defaults, spezialisierte Kompilierung, Mutation bei ungültigen Configs, Returns-Komposition, mehrperiodige Returns, verschachtelte numerische Referenzen und manuelle Äquivalenz, Ownership, Typfehler, Warm-up/FLATTEN, fehlende Beobachtungen und den bisherigen Fehlervertrag. Historische Nullwerte werden über einen symbolischen Ausdruck erzeugt, da OHLC-Preise strikt positiv sein müssen.


## TS-001.N bis P.1: Ergänzende Dokumentation

[Python-API und Mean-Reversion](#native-strategien-und-python-vergleich) dokumentiert den optionalen Build, Bindings, Ownership, Datenkonvertierung, GIL-Freigabe, Laufzeit-Lebenszyklen, Ausgabehistorien und unabhängige Referenzen. [Benchmark-Runner](../../benchmarks/run.py) beschreibt den Yahoo-Download, das eingefrorene tägliche Datenmaterial, Prüfsummen, Messgrößen und Grenzen. Die [auf diesem Rechner gemessenen Ergebnisse](../../benchmarks/results/report.md) enthalten Durchsatz, Speichergrößen und Allokationszähler. Der Snapshot umfasst MSFT, AAPL und SPY vom 04.01.2016 bis 31.12.2025 mit jeweils 2.514 Beobachtungen.

Der unabhängige numerische Referenzvergleich hat die RollingStd-Recovery für Übergänge von variablen auf konstante oder sehr kleine Varianz erweitert: Bei auslöschungsbedingt nahezu null werdendem Moment wird einmal neu gerechnet. Echte kleine Varianz bleibt erhalten, und bereits konstante Fenster behalten gewöhnliche O(1)-Updates. Exceptions und Gültigkeitsregeln bleiben unverändert. P.2 ist ausdrücklich noch offen.


## Native Strategien und Python-Vergleich

`MeanReversionStrategy` in `src/strategy/mean_reversion_strategy.*` ist eine eigenständige native StrategyPolicy, analog zu `SmaCrossoverStrategy`. Sie liest historische Schlusskurse direkt aus StrategyContext und berechnet Mittelwert und Populations-Z-Score in zwei zentrierten Durchläufen. Sie verwendet weder DSL noch StrategyGraph, Compiler, GraphRuntimeState oder Graph-Kernels. Der Aufwand ist O(window) pro auswertbarem Bar; als Signalzustand wird nur das letzte ausgegebene Target gespeichert.

Konfiguration: InstrumentIndex, window >= 2 und endliche entry > exit >= 0. Warm-up, Nullvarianz und der Bereich zwischen Entry- und Exit-Bändern erzeugen HOLD. Bei Z < -entry wird +1 ausgegeben, bei Z > entry -1, innerhalb [-exit, exit] FLATTEN. Gleiche Targets werden unterdrückt; direkte Richtungswechsel sind erlaubt. Alle übrigen Instrument-Slots erhalten das Targetgewicht null.

Beide nativen Klassen sind direkt über pybind verfügbar:

```python
native = bt.MeanReversionStrategy(instrument_index=0, window=20, entry=2.0, exit=0.5)
sma = bt.SmaCrossoverStrategy(instrument_index=0, short_window=5, long_window=20)
signals = native.signals(data)
registry = bt.InstrumentRegistry(data.instruments)
universe = bt.InstrumentUniverse(data.instruments, registry)
config = bt.BacktestConfig(initial_cash=100_000.0, bars_per_year=252.0)
engine = bt.BacktestEngine(config)
execution = bt.ExecutionModel(commission_bps=1.0, slippage_bps=2.0)
result = engine.run(native, universe, data, execution)
fresh = native.fresh_instance()
```

Instrumentindizes beziehen sich auf die Datenspalten. Konfigurationseigenschaften sind nur lesbar. Die diagnostische Methode `signals` arbeitet auf einer frischen Instanz. Vollständige Backtests laufen ausschließlich über die exponierte native BacktestEngine. Deren `run` verändert die übergebene Strategie wie in C++; es erfolgt kein automatischer Reset. Für unabhängige Läufe muss eine neue native Instanz über `fresh_instance()` oder ein neuer `GraphStrategy(compiled, overrides=...)` erzeugt werden. Der GIL wird während der nativen Ausführung freigegeben. Die native Strategie wird dabei nicht in einen Graphen übersetzt.

Die Python-Gegenstücke liegen in `examples/mean_reversion.py` und `examples/sma_crossover.py`. Die Gegenüberstellung liegt in `test/python/test_api.py` und `examples/compare_strategies.py`, nicht in einem C++-Mean-Reversion-Vergleichstest. Die frühere C++-Graph-Referenz und ihre Vergleichstests sind entfernt. Eine unabhängige reine Python-Referenz berechnet zusätzlich Statistik, Signale, Next-Bar-Fills, Kosten und Accounting. Die Checks vergleichen Signale und alle gespeicherten BacktestResult-Daten: Daten/Equity, ExecutionLog, finale AccountValuation, Rejections, AccountEventLog, PortfolioRisk-Historie, TradingActivity-Historie und PerformanceMetrics. Sie prüfen ebenfalls wiederholte Läufe, Indexierung und HOLD bei konstantem Fenster trotz bestehender Position.

Native Strategien berechnen ihre Indikatoren als unabhängige historische Fensterberechnung; Graphen verwenden inkrementelle Zeitreihen-Kernels. Auf den geprüften synthetischen und Yahoo-Datensätzen sind die beobachtbaren Ergebnisse exakt gleich. Bitweise Gleichheit aller Zwischenwerte an beliebigen Gleitkomma-Schwellengrenzen wird nicht vorausgesetzt.

Build und Vergleich:

```sh
python3.13 -m venv .venv-qbe
.venv-qbe/bin/python -m pip install -r requirements-dev.lock
cmake -S . -B build-python -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_PYTHON_BINDINGS=ON -DBUILD_BENCHMARKS=ON \
  -DPython_EXECUTABLE="$PWD/.venv-qbe/bin/python"
cmake --build build-python -j 4
ctest --test-dir build-python --output-on-failure
PYTHONPATH=build-python/python .venv-qbe/bin/python examples/compare_strategies.py \
  --csv benchmarks/data/MSFT.csv --instrument MSFT
```

Der ausführbare Python-Vergleich prüft beide Strategiearten auf den eingefrorenen MSFT-Tagesdaten von 2016–2025. Seine Zusammenfassung liegt in [strategy_comparison.json](../../benchmarks/results/strategy_comparison.json). Das C++-Backtest-Benchmark misst weiterhin GraphStrategy; dessen Mean-Reversion-Graph wird lokal über die nativen symbolischen Nodes aufgebaut und repräsentiert nicht die eigenständige native Strategie. P.2 bleibt offen.


### Direkte Bindings für BacktestResult

Die Python-`BacktestResult`-Klasse bindet direkt den gleichnamigen nativen C++-Typ. Die Python-Schnittstelle bindet konkrete Instantiierungen der bestehenden nativen Memberfunktion `BacktestEngine::run` direkt. Engine, Konfiguration, Universe und ExecutionModel werden vom Aufrufer explizit erzeugt; der Aufruf gibt das native BacktestResult zurück. Es gibt keinen `RunResult`-Wrapper, keinen zweiten Account und keine Wiederholung von Settlement oder Bewertung in der Binding-Schicht. Die native Engine und die native Ergebnisstruktur bleiben unverändert.

Alle neun gespeicherten Ergebniskomponenten sind nur lesbar exponiert:

| Native Komponente | Python-Property |
|---|---|
| dates_ | dates |
| equity_curve_ | equity_curve |
| execution_log_ | execution_log (zusätzlich fills) |
| final_valuation_ | final_valuation |
| rejections_ | rejections |
| account_event_log_ | account_event_log |
| risk_history_ | risk_history |
| trading_activity_history_ | trading_activity_history |
| metrics_ | metrics |

Die enthaltenen Typen ExecutionLog, Fill, AccountValuation, OrderRejection, AccountEventLog, AccountEvent, PortfolioRisk, TradingActivitySnapshot und PerformanceMetrics sind mit sämtlichen gespeicherten Feldern gebunden, einschließlich AccountValuation.account_event_pnl und optionaler Risiko-/Turnover-Werte. Die zugehörigen Event-, Rejection- und OrderSide-Enums sind ebenfalls verfügbar.

Native Spans werden erst beim Zugriff auf eine Property in Python-Listen umgewandelt; dabei werden gespeicherte Werte kopiert, keine Kennzahlen neu berechnet. Referenzen auf enthaltene Logs, Bewertung und Metriken behalten über `reference_internal` ihr natives Ergebnisobjekt am Leben. Die nachträglich rekonstruierten Properties `position_history`, `cash_history`, `realized_pnl_history` und `unrealized_pnl_history` entfallen, da diese nicht in der nativen Ergebnisstruktur gespeichert werden.

`examples/compare_strategies.py::assert_results_equal` vergleicht direkt alle Ergebniskomponenten und ihre Felder. Die unabhängige Python-Testreferenz prüft zusätzlich die gespeicherte Equity-Kurve, Fills und finale Bewertungswerte. Binding-Tests prüfen native Logzugriffe, Rejection-Gründe, Risiko-/Trading-Activity-Historien, optionale Werte, Schreibschutz und die Lebensdauer verschachtelter Ergebnisobjekte.


### Explizite BacktestEngine-API in Python

`BacktestConfig` bindet alle nativen Konfigurationsfelder: initial_cash, bars_per_year, trading_constraint_mode und financing. Die enthaltene FinancingConfig exponiert cash_interest_rate, borrowing_rate, short_borrow_rate, day_count_basis und dividends; DividendPayment bindet InstrumentIndex, Datum und amount_per_unit. Konfigurationen werden vom nativen Engine-Konstruktor validiert. Eine Engine besitzt ihre eigene Kopie. `engine.config` liefert eine unabhängige Momentaufnahme; Änderungen daran verändern die Engine nicht.

`InstrumentRegistry` und `InstrumentUniverse` sind native Klassen. Die Python-Registrierung unterstützt derzeit Equities. Das Universe hält den Python-Registry-Besitzer am Leben und bewahrt die native ID-Reihenfolge. `ExecutionModel(commission_bps=0, slippage_bps=0)` bindet die vorhandene native Template-Komposition aus FixedBpsSlippage und ProportionalCommission; die Kosten gehören zum ExecutionModel und nicht zur BacktestConfig.

```python
compiled = graph.compile(universe)
instance = bt.GraphStrategy(compiled, overrides={"weight": 0.5})
result = engine.run(instance, universe, data, execution)
```

Die Engine-Methoden sind direkte pybind-Bindings von `BacktestEngine::run<S, E>` für MeanReversionStrategy, SmaCrossoverStrategy und GraphStrategy. Es gibt keine `run`-Methode mehr auf CompiledStrategy oder den Strategieklassen und keinen alternativen Binding-Backtest. CompiledStrategy bleibt ein unveränderlicher Plan mit diagnostischen `evaluate`-/`signals`-Methoden; GraphStrategy besitzt den veränderlichen Ausführungszustand.

Zusätzlich akzeptiert `engine.run(compiled, universe, data, execution)` einen CompiledStrategy-Plan direkt. Dieser spezifische Overload wird vor dem Python-Fallback registriert, erzeugt pro Aufruf eine frische GraphStrategy mit Parameterdefaults und delegiert an denselben nativen Engine-Loop. Konstruktion und Ausführung laufen ohne GIL; der Plan bleibt unverändert. Wiederholte Läufe besitzen unabhängige Runtime- und Emissionszustände, auch nach einem fehlgeschlagenen Lauf. Für Parameter-Overrides oder explizit vom Aufrufer gehaltenen Zustand bleibt `GraphStrategy(compiled, overrides=...)` verfügbar. Der Strategy-Typalias und die Engine-Stubs akzeptieren beide Formen.

Das entspricht der nativen Zustandssemantik: Die Engine setzt Strategien nicht zurück und kopiert sie nicht automatisch. Ein erneut verwendeter nativer Signalzustand kann daher Signale unterdrücken; ein zustandsbehafteter Graph verweigert einen Neustart bei Bar null. Neue unabhängige Runs benötigen neue Strategieinstanzen. Die Engine selbst ist für mehrere Läufe wiederverwendbar. Die Methoden binden die native Memberfunktion mit `gil_scoped_release`; Argumentkonvertierung und Ergebnisübertragung geschehen mit gehaltenem GIL.

Python-Tests prüfen die direkte API, fehlende Strategie-`run`-Methoden, explizite Graph-Instantiierung, erhaltenen Strategie-Zustand, unabhängige Config-Kopien, Registry-Lebensdauer, Kosten und native Validierung. Cash-Interest- und Dividend-Tests prüfen außerdem vollständige native AccountEventLog-Einträge durch die exponierte FinancingConfig. Beispiele, Vergleiche und Laufzeitmessungen rufen dieselbe Engine-API auf.

### Typisierter Python-Layer und erste Plots

`python/backtesting` enthält nun den öffentlichen Python-Layer und die private native Extension. Die native Schnittstelle wird durch `_backtesting.pyi` direkt neben der Extension beschrieben; die bisherige doppelte Fassade `__init__.pyi` entfällt. `__init__.py` exportiert die tatsächlichen nativen Klassen, `types.py` stellt gemeinsame Array- und Strategy-Typaliase bereit, und `py.typed` kennzeichnet das ausgelieferte Paket.

`backtesting.plotting` bietet `equity`, `drawdown` und `overview`. Die Signaturen stehen inline in den Python-Dateien. Matplotlib wird erst beim Erzeugen eines Plots geladen und gehört zur optionalen `plot`-Dependency. Funktionen akzeptieren vorhandene Axes oder erzeugen eine neue Figure; sie rufen nie automatisch show auf. Die Übersicht extrahiert die native Equity-Kurve einmal für beide Panels. Der Drawdown ist eine positive prozentuale Darstellungsableitung aus Equity und laufendem Maximum; offizielle native Kennzahlen und Ergebnisdaten bleiben unangetastet. Es gibt keinen zusätzlichen BacktestResult-Wrapper oder Accounting-Replay. Risiko-/Activity-Panels sind noch nicht Teil dieses ersten Plotting-Inkrements.

`pyproject.toml` bündelt Extension, Python-Dateien, Stubs und py.typed über scikit-build-core/CMake in einem Wheel. Install-Komponenten verhindern das Mitliefern von Eigen-/C++-Entwicklungsdateien. CMake respektiert BUILD_TESTING und kopiert im Entwicklungsbuild die gesamte Python-Paketstruktur. Ein installiertes Wheel wurde außerhalb der Quellpaketstruktur mit der nativen Engine und PNG-Export geprüft.

Die Qualitätssicherung umfasst strikt typgeprüfte Nutzungsbeispiele, abgelehnte falsche Argumente, Runtime-/Stub-Abgleich, native Klassenidentität, Import ohne Matplotlib, exakte Equity-/Drawdown-Daten, bestehende Axes und PNG-/SVG-Export. Die wenigen Stubtest-Ausnahmen benennen explizit pybind-Metaklassen sowie die generischen, nicht öffentlichen Konstruktoren C++-erzeugter Objekte. Der normale Engine-Aufruf und die GIL-Freigabe bleiben unverändert.


Für die Entwicklung verwendet scikit-build-core die Paketentdeckung `wheel.packages = ["python/backtesting"]`. Dadurch verweisen Editable-Installationen direkt auf die Python-Quellen; die native Extension wird über CMake installiert. Normale CMake-Installationen können die Python-Quellen zusätzlich über die Komponente `python_sources` installieren. Die lokale VS-Code-Konfiguration verweist auf `.venv-qbe` und die Analysepfade `python`/`examples`; Pytest erhält den Beispielpfad aus pyproject.toml.

### Python-Strategy-Adapter und Dreiwegevergleich

`bindings/python_strategy.*` ergänzt einen Python-Callback-Pfad ohne Änderung des C++-Cores. Ein kurzlebiger `PythonStrategyAdapter` validiert und hält die gebundene Python-Methode `on_bar`, konvertiert ihre Rückgabe und erfüllt das bestehende `StrategyPolicy`-Concept. Eine zusätzliche Klasse `PythonStrategy` entfällt vollständig. Der zusätzliche Engine-Overload akzeptiert das Python-Objekt direkt, erstellt diesen Adapter und delegiert genau einmal an `BacktestEngine::run`. Er enthält keinen eigenen Bar-Loop, kein Accounting und kein Result-Replay. Native und Graph-Overloads behalten ihre direkten Member-Bindings; der generische Python-Overload wird zuletzt registriert. Tests mit absichtlich fehlschlagenden Python-Callbacks auf nativen Strategie-Unterklassen prüfen, dass die spezifischen Overloads Vorrang behalten.

Beim Aufruf von `engine.run(callback, universe, data, execution)` werden Argumente unter dem GIL konvertiert. Die Marktdaten-Bindings verwenden einen `shared_ptr`-Holder. Der Run-Adapter hält die Daten während des nativen Laufs; der GIL wird um den Engine-Aufruf freigegeben und ausschließlich für jeden Python-Callback wieder angefordert. Der Callback liefert `None`, native `TargetWeights` oder native `TargetQuantities`; die bestehende OrderGenerator-Validierung prüft vollständige, endliche Targets. Python-Ausnahmen durchlaufen die native Stack-Abwicklung und kommen mit ihrem ursprünglichen Traceback zurück. Vor der Ergebnisübertragung und der Zerstörung des Adapters samt Python-Callback ist der GIL wieder gehalten. Das Python-Strategieobjekt bleibt über Aufrufe hinweg dasselbe; nur der technische Adapter entsteht pro Run neu.

Der native `StrategyContext` erhält im Engine-Loop zusätzlich den Account, die aktuelle Schlussbewertung und das PendingOrderBook als geliehene, konstante Referenzen. Positionsmengen und durchschnittliche Einstiegspreise stammen aus gebuchten Fills; Pending-Mengen beschreiben separat die offenen Restorders. Cash/Equity entsprechen der Bewertung nach Financing und Ausführung am aktuellen Bar. Ein Marktdaten-Konstruktor bleibt für Graph-Auswertungen und Signaldiagnostik verfügbar; Portfolio-Abfragen werfen dort `logic_error`, statt erfundene Nullbestände zu liefern. `hasTradingState()` unterscheidet beide Fälle.

Der als `StrategyContext` exponierte Binding-Kontext hält gemeinsame Marktdatenownership und einen festen Bar-Index. Er kopiert Cash, Equity und je Instrument Positionsmenge, Einstiegspreis und Pending-Menge aus dem aktuellen nativen Kontext. Referenzen auf den kurzlebigen Account oder das PendingOrderBook werden nicht nach Python weitergereicht. Gespeicherte Kontexte bleiben nach dem Lauf gültig und ändern ihre Portfolioinformationen nicht nach späteren Fills. NumPy-Historien sind unabhängige chronologische Kopien. Python exponiert `cash`, `equity`, `in_position`, `position_quantity`, `average_entry_price` und `pending_quantity`; instrumentbezogene Methoden akzeptieren Index oder ID. SMA und die Python-Pair-Strategie verwenden den tatsächlichen Ausführungszustand statt bloßer zuletzt angeforderter Targets. SMA besitzt nur für Marktdaten-Diagnostik weiterhin eine lokale Emissionshistorie.

`StrategyCallback` ist ein öffentliches Python-Protocol für Typprüfung und Autovervollständigung; Vererbung ist nicht erforderlich. Der bestehende `Strategy`-Union enthält zusätzlich `StrategyCallback`; auch die Engine-Signatur akzeptiert strukturell passende Python-Klassen. Native Rückgabetypen, Kontext und Bar-Snapshots sind in `_backtesting.pyi` beschrieben.

`examples/python_strategies.py` implementiert Mean Reversion und SMA unabhängig als Python-Callbacks. `examples/compare_strategies.py` vergleicht native C++-Policies, kompilierte Graphen und diese Python-Callbacks anhand der gespeicherten nativen Result-Komponenten. Die automatisierten Vergleiche umfassen MSFT, AAPL und SPY mit täglichen Yahoo-Daten von 2016 bis 2025 sowie synthetische Daten für Warm-up, konstante Preise, Signale, Kosten, Financing, Cash-Constraints und die Auswahl des zweiten Instruments. Zusätzliche Tests prüfen HOLD/FLATTEN mit Quantity-Targets, Context-/Callback-Lebensdauer, History-Grenzen, Fehler/Tracebacks, Target-Validierung, Thread-Aufrufe mit unabhängigen Strategien und Typinformationen.

### Wählbarer Backtest-Report und native Signalhistorie

Die Engine speichert bei `BacktestConfig.record_signals=true` jeden ausgegebenen PortfolioTarget als StrategySignal mit Entscheidungsbar, Datum und unverändertem Target. HOLD erzeugt keinen Eintrag. Ein Signal bleibt auch dann enthalten, wenn daraus kein Fill entsteht, eine Order abgelehnt wird oder das Signal erst am letzten Bar entsteht. Signalhistorie und Fill-Log werden weder gleichgesetzt noch durch erneute Strategieausführung rekonstruiert. Die Aufzeichnung kann deaktiviert werden; `BacktestResult.signals_recorded` unterscheidet deaktivierte Aufzeichnung von einer gültigen leeren Historie. Instrumentreihenfolge und bars_per_year werden im Ergebnis mitgeführt.

PerformanceMetrics enthält zusätzlich eine optionale annual_return: geometrische Annualisierung über n-1 Renditeintervalle mit der konfigurierten Bar-Frequenz. Bei weniger als zwei Beobachtungen oder nicht darstellbarem Annualwert bleibt sie leer; die übrigen definierten Kennzahlen bleiben verfügbar. Die Berechnung findet nativ statt, nicht in der Plot-Schicht.

HistoricalMarketData exponiert für die Darstellung eine Datumsfolge und unabhängige OHLCV-Arrays je Instrument. Price-Plots prüfen Datums- und Instrumentreihenfolge gegen das Result. OHLC-Bars markieren positive und negative Targets am Close des Entscheidungsbars; flache Targets bleiben protokolliert, werden aber nicht gezeichnet. Marker bezeichnen gewünschte Holdings, keine ausgeführten Kauf-/Verkaufsorders.

`plotting.overview` kombiniert wählbare prices/equity/drawdown/performance-Panels; prices expandiert auf die gewählten Instrumente. Alle Ansichten sind auch einzeln mit eigener Axes aufrufbar. Die Performance-Tabelle verwendet die nativen Result-Kennzahlen und kann einen Buy-&-Hold-Result gegenüberstellen. Die Benchmark-Kurve wird unabhängig davon über `show_benchmark=True` beziehungsweise `--benchmark` aktiviert. Vergleiche verlangen dieselben Datenzeitpunkte, Startwerte und Annualisierungsfrequenzen.

`plotting.buy_and_hold` führt eine kleine Target-Policy durch die vorhandene native BacktestEngine aus: einmalige Gewichte am ersten Close, danach HOLD. Der Standard ist gleichgewichtet; explizite nichtnegative Gewichte müssen eins ergeben. Konfiguration und ExecutionModel werden vom Aufrufer übergeben, damit Commission, Slippage, Financing und Admission vergleichbar sind. Es gibt keine zweite Buchungs- oder Backtest-Schleife in Python. Beispiel: `examples/plot_backtest.py --panels prices equity performance`.
