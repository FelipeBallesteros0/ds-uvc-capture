# Entorno de compilación (2026-08-05)

Instalado **sin sudo**, en espacio de usuario: `~/devkitpro`. Variables en `~/.bashrc`:

```bash
export DEVKITPRO=$HOME/devkitpro
export DEVKITARM=$DEVKITPRO/devkitARM
export PATH=$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH
```

## Versiones (las que exige este proyecto — NO actualizar)

| Pieza | Versión | Motivo |
|---|---|---|
| devkitARM | r67.1 (gcc 15.2.0, binutils 2.45.1, newlib 4.6.0) | la del M1 original |
| libnds | **1.8.3** (pre-calico) | libtwl/dspico-usb-examples no funciona con calico |
| devkitarm-rules | **1.5.0** (pre-calico) | ídem; sin inyección de calico en ds_rules |
| devkitarm-crtls | 1.2.6 | |
| bin2s | compilado de devkitPro/general-tools | lo usa el arm9 para los .nbfc |
| ndstool | **el bundled del repo** (`GBARunner2/ndstool`, v2.0.3) | bug PHDR en versiones nuevas |

## Origen de los paquetes

El repo oficial de devkitPro ya no sirve estas versiones (y Cloudflare bloquea curl).
Todo salió del espejo histórico de Leseratte:

```
https://wii.leseratte10.de/devkitPro/devkitARM/r67 (2026-01)/
https://wii.leseratte10.de/devkitPro/devkitARM/devkitarm-rules/
https://wii.leseratte10.de/devkitPro/libnds/libnds_1.8.3 (2024-09-04)/
```

Los `.pkg.tar.zst` se extraen con `tar -x --strip-components=2` dentro de `~/devkitpro`
(si no hay binario zstd: `pip install --user zstandard` y descomprimir con Python).
`bin2s` se compila directo: `gcc -O2 -DPACKAGE_STRING='"bin2s"' -o bin2s bin2s.c`.

## Compilar

```bash
cd GBARunner2
make -C arm7/crt0 && make -C arm9/crt0   # solo la primera vez
make                                      # → GBARunner2.nds
```

## Ciclo rápido de pruebas (sin sacar la SD del cartucho)

`roms/mass-storage.nds` (ejemplo oficial del DSpico) expone la microSD del
cartucho como unidad USB en el PC. El ciclo completo:

1. **Encender el DS sin cable USB** → cargar `mass-storage.nds` desde el menú
2. Conectar el cable USB → la SD aparece como unidad en Windows
3. `./desplegar_sd.sh` — encuentra la unidad (etiqueta DSPICO) y copia el
   build como `GBARunner2_captura.nds`
4. Expulsar la unidad en Windows, apagar el DS, desconectar el USB,
   encender de nuevo (sin cable) y cargar `GBARunner2_captura.nds`

La SD nunca sale del cartucho.

## Orden de encendido (verificado en hardware, 2026-08-05)

**Nunca encender el DS con el USB ya conectado**: el RP2040 arranca alimentado
por el USB antes de que el DS inicialice el bus del cartucho, y el DS dice
"no se detecta ninguna tarjeta DS". La secuencia que funciona:

1. Encender el DS **sin cable**
2. Cargar el `.nds` que use USB
3. Conectar el cable **después** — el dispositivo enumera en ese momento

(El plan original de marzo decía "conectar USB antes de encender"; en este
hardware es al revés.)

Build stock de referencia: ~263 KB (el M1 original reportó 265 KB).

## Arreglos que ya están commiteados (antes vivían solo en el entorno)

- `arm9/source/fat.h` — stub que redirige a `fat/ff.h` (FatFs); antes estaba
  metido a mano en el include del toolchain y se perdió con él.
- `arm9/source/uvc_setup.cpp` — stub de `uvc_setup_colorbars`; el commit de strip
  borró la implementación pero `setup.s` conservó la llamada, así que el master
  commiteado no linkeaba.
- `GBARunner2/tinyusb` — symlink ahora relativo (`../dspico-usb-examples/libs/tinyusb`).
