# Rapport Projet STM32 
### Achille Blanc--Mounier - Thibaut Espi 

## Utilisation 
L'utilisateur branche la carte, équipée d'une carte fille, et lance **GTKTerm**. 
Une interface apparaît, lui demandant de rentrer une séquence de caractère, de plus, la carte joue déjà les notes LA, SI, DO (en boucle).
L'utilisateur peut rentrer une séquence en tenant compte des instruction suivantes : 

* Chaque instruction est séparée par un ou plusieurs espaces
* Les notes sont représentées par des lettres (correspondant à la notation anglophone) : Ex : A = La, B = Si, etc... , N = pause/silence et ? = note aléatoire (entre 300Hz et 3000Hz)
* Un # peut être collé derrière la lettre pour l'élever d'un demi-ton (dièse)
*  Une lettre (ou le # ) peut être suivi (toujours collé) de :X avec X une unité de temps compris entre 1 et 9. Par défaut (sans les : ) la note sera joué 1 unité de temps :
	Ex : 
	  - A:3 joue un La pendant 3 unités de temps 
	  - C# joue un Do# pendant 1 unité de temps 
- Un chiffre (entre 0 et 9) isolé sera considéré comme un changement d'octave pour les notes suivantes. L'octave par défaut est 3 et correspond à celle du La 440Hz.
  
Une fois la séquence entière entrée, l'utilisateur doit appuyer sur la touche ENTRÉE, puis sur le bouton poussoir de la carte fille, ce qui changera la séquence jouée par la carte. 

## Travail réalisé 

- Implémentation du buzzer passif (timer PWM) 
- Implémentation des notes (struct et constantes) avec possibilité de faire des notes aléatoires 
- Stockage des caractères lus via la ligne série dans un buffer et traduction des caractères en notes (fréquence + durée) 
- Changement de séquence via un bouton d'interruption 
- Lecture d'une séquence en utilisant le systick 
- Modulation de la vitesse avec le potentiomètre. 

Bug rencontré de temps en temps : il arrive que la séquence se bloque sur une note, et dans ce cas, il faut reset la carte.

## Points importants 

- **Boucle principale** : Elle gère les variations de vitesse avec le potentiomètre (agit sur la fréquence du systick), ainsi que l'appel de la fonction void convert_buffer() de conversion des char du buffer USART en notes (fréquence/durée), et du nettoyage du buffer. 
- **Buzzer** : Le buzzer fonctionne avec un timer PWM, initialisé via une fonction appelée dans le main. On modifie la hauteur de la note en modifiant la fréquence de vibration du buzzer, et donc en agissant sur le paramètre ARR (Auto-Reload Register) du timer. (le calcul de ARR dépend de la fréquence de APB1 : `get_APB1CLK()` ) 
- **USART** : L'USART permet de lire des caractères entrés via la ligne série, et une interruption permet, lorsqu'un caractère est lu, de l'afficher et de le stocker dans un buffer pour qu'il soit traité une fois la séquence terminée (le flag global END_SEQ permet à la boucle principale de savoir quand l'utilisateur appuie sur **ENTRÉE** pour finir la séquence). 
- **Lecture de la séquence avec le systick** : Le systick fait appel à la fonction de changement de fréquence du buzzer selon le compteur `cpt_systick` et les durées, stockées dans un tableau `DURATIONS` pour faciliter l'algorithme. 
- **Conversion du buffer** : La fonction `void convert_buffer()` "parse" le buffer, itérant sur les caractères pour repérer des patterns (selon les consignes d'utilisation citées plus haut) et les convertir en une séquence de notes, stockées dans un tableau `NEXT_SEQ` , dont les valeurs remplaceront celles de la séquence actuelle `SEQ` à l'interruption du bouton poussoir.
## Idées pour aller plus loin 

- Rajouter des LED qui clignoteront pendant la lecture de la séquence 
- Avoir la possibilité d'enregistrer plusieurs séquences et les sélectionner via les interrupteurs de la carte fille 
- Avoir plus de possibilité de "composition" : par exemple des syntaxes de boucles via la ligne série pour répéter une suite de notes.
