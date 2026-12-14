# ProPad

Usa el Switch Pro Controller como control de Xbox 360, respetando las letras (A = A).

## Uso

Icono redondo con una "A" junto al reloj (puede estar en la flecha `^`). Un clic abre el menú:

- **Activado**: enciende o apaga el remapeo.
- **Botones**: por letra, por posición, o cada botón a mano.
- **Zona muerta**, **Vibración**, **Iniciar con Windows**, **Salir**.

Color del icono: verde = funcionando, ámbar = esperando el control o hay un aviso, gris = desactivado.

Si Steam o un juego ya estaban abiertos al activar, apaga y enciende el control (o reinicia Steam).

## Requisitos

- [ViGEmBus](https://github.com/nefarius/ViGEmBus): crea el Xbox virtual.
- [HidHide](https://github.com/nefarius/HidHide): oculta el control real para que no haya doble entrada.

## Compilar

Necesita Visual Studio Build Tools con C++.

```powershell
.\build.ps1
```

```powershell
.\build\test.exe
```

`test.exe live 15` muestra lo que se pulsa en el control (con ProPad cerrado).

```powershell
.\install.ps1
```

Si ProPad se cierra a la fuerza y el control queda oculto, vuelve a abrirlo y desactívalo.
