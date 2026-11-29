# ¿Qué hace el script prueba.sh?
1. Vacía la lista del módulo para garantizar la fiabilidad del test.

2. lanzamos 8 hilos productores/consumidores en paralelo:
   * Cada hilo opera sobre un rango numérico disjunto de 600 elementos (es decir: `1..600`, `601..1200`, ..., `4201..4800`), evitando colisiones entre valores de distintos hilos.
   Cada hilo se divide en:
   * Insercción: Añade los 600 enteros a la lista.
   * Borrado: Elimina únicamente los enteros pares de su rango.

3. Simultáneamente a las inserciones y borrados, se lanzan otros 8 procesos en segundo plano que ejecutan `cat /proc/modlist` 50 veces cada uno (400 lecturas totales). El objetivo de esto es estresar el recorrido de la lista detectando posibles errores (e.g. ir a leer un nodo y que se borre cuando vamos a acceder al siguiente).

4. Espera con `wait` a que finalicen los subprocesos lanzados.
   * Lee el contenido final de modlist, lo ordena numéricamente (`sort -n`) y lo compara con el conjunto teórico esperado (los números impares comprendidos entre `1` y `4800`). Si estos son iguales, habremos verificado que, efectivamente, se han insertado y borrado todos los elementos que se tenían que insertar y borrar.
