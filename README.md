# enseash — Ensea in the Shell

TP de synthèse de Programmation système, 2ᵉ année, Majeure Informatique (ENSEA).

**Hugo MATHOUX et Samuel GOMRI**

Objectif : réaliser un micro shell, `enseash`, qui lance des commandes et affiche leur code de sortie et leur temps d'exécution.

## Compilation et exécution

```bash
make              # compile un exécutable par question (enseash_q1, enseash_q2, ...)
./enseash_q1
make clean
```

## Organisation du dépôt

- Un fichier source par question : `enseash_qN.c` reprend le fichier de la question précédente et ajoute la nouvelle fonctionnalité.
- Un commit à la fin de chaque question.
- Le `Makefile` est celui fourni en TD : il compile chaque `.c` du dossier en un exécutable du même nom.

Règles suivies dans tout le code (consignes du sujet) :

- code en anglais (noms et commentaires) ;
- pas de `printf` : affichage uniquement avec `write` ;
- pas de `system` ;
- fonctions `strn…` pour les chaînes ;
- constantes nommées (`#define`), pas de nombres « magiques » ;
- vérification du retour de chaque appel système.

## Question 1 — Message d'accueil et prompt

```
$ ./enseash_q1
Bienvenue dans le Shell ENSEA.
Pour quitter, tapez 'exit'.
enseash %
```

- Le message d'accueil et le prompt sont des constantes (`WELCOME_MESSAGE`, `PROMPT`).
- `write_message()` écrit une chaîne sur un descripteur avec `write`. La longueur est calculée par `strnlen`, bornée par `MAX_MESSAGE_SIZE`.
- `write` peut écrire moins d'octets que demandé, donc `write_message()` boucle jusqu'à ce que tout soit écrit.
- En cas d'erreur (`-1`), on affiche la cause avec `perror` et on quitte avec `EXIT_FAILURE`. Test : `./enseash_q1 >&-` (sortie standard fermée) affiche `write: Bad file descriptor`.
- À cette question, le programme s'arrête juste après le prompt. La lecture des commandes arrive à la question 2.

## Question 2 — Exécution de la commande saisie (REPL)

```
$ ./enseash_q2
Bienvenue dans le Shell ENSEA.
Pour quitter, tapez 'exit'.
enseash % date
Thu Dec 10 09:10:47 CET 2026
enseash % hostname
Hugo
enseash % notacommand
notacommand: No such file or directory
enseash %
```

- **a) Lecture** : `read_command()` lit l'entrée standard avec `read`, dans un tampon de `MAX_COMMAND_SIZE` octets. On garde une place pour le `'\0'` final, puis on enlève le `'\n'` laissé par la touche Entrée.
- **b) Exécution** : `execute_command()` fait un `fork`. Le fils remplace son code par la commande avec `execlp`, qui cherche l'exécutable dans le `PATH`. Le père attend la fin du fils avec `waitpid`. Si `execlp` échoue, il revient : le fils affiche alors l'erreur avec `perror` puis se termine avec `exit`. Sans cet `exit`, le fils continuerait en tant que second shell.
- **c) Retour au prompt** : tout se passe dans une boucle `while` qui réaffiche le prompt après chaque commande. Une ligne vide redonne directement le prompt.
- Si `read` renvoie 0 (fin de l'entrée), la boucle s'arrête pour ne pas tourner à l'infini. La commande `exit` et le message de sortie arrivent à la question 3.
- Limite : `read` renvoie ce qui est disponible à ce moment-là. Au clavier, c'est une ligne à la fois. Si plusieurs lignes arrivent en même temps dans un tube (`printf "date\nls\n" | ./enseash_q2`), elles sont lues comme une seule commande.

## Question 3 — Sortie du shell avec `exit` ou `<ctrl>+d`

```
$ ./enseash_q3
Bienvenue dans le Shell ENSEA.
Pour quitter, tapez 'exit'.
enseash % date
Thu Dec 10 09:41:33 CET 2026
enseash % exit
Bye bye...
$
```

- `is_exit_command()` compare la commande à `EXIT_COMMAND` avec `strncmp` sur `sizeof(EXIT_COMMAND)` octets. Ce nombre compte le `'\0'` final, donc seule la commande exacte `exit` fait quitter : `exitfoo` est lancée comme une commande ordinaire.
- `<ctrl>+d` ne crée pas de caractère : le terminal signale simplement la fin de l'entrée, et `read` renvoie alors 0. `read_command()` renvoie -1 dans ce cas, et la boucle s'arrête. On écrit d'abord un retour à la ligne, parce que le curseur est encore juste après le prompt.
- Dans les deux cas, on sort de la boucle, on affiche `EXIT_MESSAGE` (« Bye bye... ») et le programme se termine avec `EXIT_SUCCESS`.
- `exit` est géré par le shell lui-même (une commande interne, comme dans bash), sans `fork`. Lancée dans un processus fils, elle ne terminerait que le fils.

## Question 4 — Code de retour (ou signal) dans le prompt

```
$ ./enseash_q4
Bienvenue dans le Shell ENSEA.
Pour quitter, tapez 'exit'.
enseash % true
enseash [exit:0] % false
enseash [exit:1] % cat
                       (cat tué depuis un autre terminal : pkill -9 cat)
enseash [sign:9] % date
Thu Dec 10 09:48:25 CET 2026
enseash [exit:0] %
```

- `execute_command()` renvoie maintenant l'entier `status` rempli par `waitpid(pid, &status, 0)`. Ce statut est ensuite passé à `display_prompt()`.
- `display_prompt()` décode le statut avec les macros de `<sys/wait.h>` :
  - `WIFEXITED(status)` est vrai si la commande s'est terminée normalement. `WEXITSTATUS(status)` donne alors son code de retour, affiché `[exit:N]` ;
  - `WIFSIGNALED(status)` est vrai si un signal a tué la commande. `WTERMSIG(status)` donne alors le numéro du signal, affiché `[sign:N]`.
- Le prompt est construit avec `snprintf`, dans un tampon de `MAX_PROMPT_SIZE` octets, puis affiché avec `write`. `snprintf` ne fait qu'écrire dans une chaîne, jamais sur la sortie, et la taille donnée empêche tout dépassement du tampon. Dans les formats, `%%` produit un `%`.
- Avant la première commande, `status` vaut `NO_STATUS` : on affiche le prompt simple. Une ligne vide garde le statut de la dernière commande lancée, comme `$?` dans bash.
- Si une commande n'existe pas, le fils se termine avec `EXIT_FAILURE`, donc le prompt affiche `[exit:1]`.

## Question 5 — Temps d'exécution avec `clock_gettime`

```
$ ./enseash_q5
Bienvenue dans le Shell ENSEA.
Pour quitter, tapez 'exit'.
enseash % true
enseash [exit:0|1ms] % false
enseash [exit:1|5ms] % cat
                       (cat tué au bout d'environ 1,4 s : pkill -9 cat)
enseash [sign:9|1372ms] % date
Thu Dec 10 11:00:57 CET 2026
enseash [exit:0|10ms] %
```

- `execute_command()` lit l'horloge juste avant le `fork` et juste après le `waitpid`. La différence est le temps passé par la commande, création du processus comprise. Elle est rendue en millisecondes, par un pointeur `elapsed_ms`.
- `get_time()` appelle `clock_gettime(CLOCK_MONOTONIC, …)` et vérifie son retour. On utilise `CLOCK_MONOTONIC` et non `CLOCK_REALTIME` : l'horloge « murale » peut être modifiée pendant la mesure, à la main ou par NTP, alors que l'horloge monotone ne recule jamais. C'est la bonne horloge pour mesurer une durée.
- `elapsed_milliseconds()` convertit l'écart entre deux `struct timespec` (`tv_sec` + `tv_nsec`) en millisecondes, avec les constantes `MS_PER_SECOND` et `NS_PER_MS`. Le calcul reste juste quand `tv_nsec` de fin est plus petit que celui de début : la partie en secondes compense.
- Les formats du prompt deviennent `[exit:%d|%ldms]` et `[sign:%d|%ldms]`. Une ligne vide garde le statut et la durée de la dernière commande.
- Remarque : une commande inexistante peut prendre plusieurs centaines de ms sous WSL, car `execlp` essaie chaque dossier du `PATH`, qui contient ici beaucoup de dossiers Windows (`/mnt/c/...`) lents à parcourir.
