# MikuMikuSwitchPlugin, también para Switch 2 (nx2-flow)

Este es un fork de [lsmsmx/MikuMikuSwitchPlugin](https://github.com/lsmsmx/MikuMikuSwitchPlugin), el plugin con el que *Hatsune Miku: Project DIVA Mega Mix* carga mods de PC. El plugin es trabajo suyo: su página está [en el README](README.md#mikumikuswitchplugin). Esta rama hace que funcione también en una **Switch 2 con [nx2-flow](https://github.com/Olmectron/nx2-flow)**, y añade lo que [eden-to-switch](https://github.com/leleletus/eden-to-switch) necesita para Eden Project.

**¿Solo quieres jugar?** Usa [eden-to-switch](https://github.com/leleletus/eden-to-switch): prepara toda la SD, con este plugin dentro. Si tienes dudas de este fork, abre un issue aquí; no molestes al autor original.

## Qué cambia este fork

| | |
|---|---|
| Switch 2 | nx2-flow no deja que un mod escriba en el código del juego mientras corre. `build.sh switch2` prepara antes todos los hooks y parches: la mitad en `subsdk9` y la otra mitad en un `.ips` para el código del juego |
| `full_resolution` | Ninguna canción baja el tamaño de su 3D (28 de las del juego lo hacen en portátil). Para Switch 2 |
| `res_scaler` | Por debajo de 1, el tamaño del 3D de una canción con el aspecto Future Tone. El aspecto Mega Mix y los menús quedan como los hace el juego |
| `skip_notices` | Salta los dos avisos que van antes del logo de SEGA |
| Página de inicio de un pack | Un mod con un `start_page.txt` muestra su propia página antes del logo de SEGA, con su voz. Cada pulsación acaba una parte: la página, el logo y el vídeo de apertura |
| `bot_play` | El bot (ZR en la lista de canciones) está apagado, y el juego no lo menciona, si no activas esto. No guarda puntuaciones, puntos ni Player Rank |
| Mix Mode | Solo muestra las canciones que tienen notas para ese modo; así las de los packs de PC ya no cierran el juego |
| Letras | Las líneas de más de 75 bytes salen enteras (de la versión 13 del original), estrechadas para que quepan en la pantalla y en un solo renglón |
| Aspecto Future Tone (L3) | Las caras ya no salen casi blancas en el menú de personalización, sus imágenes de trajes y accesorios son las de Future Tone si el juego las tiene, y *Catch the Wave* también se dibuja con este aspecto |

Los ajustes están en `MikuMikuSwitchPlugin/config.toml`, que el plugin escribe la primera vez.

Parte del commit `83e344a` del original. Lo que se añadió allí después todavía no está aquí.

## Requisitos

- Tu propio *Project DIVA Mega Mix*, `01001CC00FA1A000`, **versión 1.0.6**. Las versiones japonesa y coreana no se han probado con este fork.
- **Switch 1**: Atmosphère.
- **Switch 2**: kaiHEN `20261201` o posterior, y un **nx2-flow posterior a la 0.9.2** que traiga el [#184](https://github.com/Olmectron/nx2-flow/pull/184) y el [#185](https://github.com/Olmectron/nx2-flow/pull/185) (el [#186](https://github.com/Olmectron/nx2-flow/pull/186) y el [#187](https://github.com/Olmectron/nx2-flow/pull/187) son recomendables). Mientras sale, hay [una compilación con todos](https://github.com/leleletus/nx2-flow/releases).

## Cómo se instala

Descarga el `.zip` de tu consola en las [versiones](../../releases) y copia lo que trae a la raíz de la SD. Las rutas están en [el README](README.md#installing-it).

En Switch 2, deja en `nx2-flow/01001cc00fa1a000/game.cfg` una línea de cada: `sdcard=on` y `modson=<un nombre>|miku_plugin`, y abre el juego con el **game loader** de nx2-flow. Los dos archivos tienen que ser **de la misma compilación**, y estar los dos encendidos o los dos apagados: con uno solo, el juego se cierra. nx2-flow con el #187 se encarga solo de eso, si las dos carpetas se llaman igual.

## Cómo se compila

Necesitas [devkitPro](https://devkitpro.org/wiki/Getting_Started) con devkitA64, y Python 3. Las órdenes están en [el README](README.md#building-it).

Para Switch 2, `DIR` es el `exefs` desempaquetado de tu propio juego con su actualización 1.0.6 (`main`, `sdk`, `subsdk0`…), y Python necesita `lz4` (`pip install lz4`). En este repositorio no hay ningún archivo del juego.

Si añades, mueves o quitas un hook o un parche, hay que volver a hacer la lista `tools/hooks_main.json`: `build.sh record` crea un plugin que no cambia nada y escribe en el log todo lo que haría.

## Qué se ha probado

| | |
|---|---|
| Switch 2, sistema 23.0.1, con el game loader de nx2-flow abierto sobre un juego de Switch 1 | **En la consola**: Eden Project 5.6, 1080p a 60 fps en el dock y en portátil, aspecto Future Tone, bot, el inicio y sus tres pulsaciones, Mix Mode, alrededor de una docena de canciones |
| Todas las canciones de Eden Project 5.6 | En un emulador, con el bot: las 238 llegan al final |
| Switch 1 | Solo en un emulador. **Todavía no en una consola de verdad**: si lo pruebas, cuéntalo |
| Letras largas, y el aspecto Future Tone en el menú de personalización y en *Catch the Wave* | Solo en un emulador |
| Sin probar | En Switch 2: el modo debug, la cámara libre, las ventanas de ImGui, las notas propias de New Classics y grabar movimientos. Están dentro, pero nadie los ha probado allí |

## Licencia

GPL-2.0, como el original. Todos los créditos del original están [en el README](README.md#credit).

---

[Read in English](README.md)
