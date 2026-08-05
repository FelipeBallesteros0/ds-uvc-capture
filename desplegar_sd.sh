#!/bin/bash
# Despliega el build a la SD del DSpico SIN sacarla del cartucho.
#
# Flujo: enciende el DS SIN cable, carga roms/mass-storage.nds, conecta el
# USB (la SD aparece como unidad en el PC) y corre este script. Después:
# expulsar la unidad en Windows, apagar el DS, desconectar el USB, encender
# de nuevo sin cable y cargar GBARunner2_captura.nds.
# OJO: nunca encender el DS con el USB ya conectado — el DS no ve el cartucho.
#
# Uso: ./desplegar_sd.sh [archivo.nds]   (por defecto GBARunner2/GBARunner2.nds)

set -e
cd "$(dirname "$0")"

ORIGEN="${1:-GBARunner2/GBARunner2.nds}"
DESTINO_NOMBRE="GBARunner2_captura.nds"
PS=/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe

if [ ! -f "$ORIGEN" ]; then
    echo "No existe $ORIGEN — ¿compilaste? (make en GBARunner2/)" >&2
    exit 1
fi

# Buscar la unidad por etiqueta DSPICO (FAT32, extraíble)
LETRA=$($PS -NoProfile -Command \
    "Set-Location C:\\; (Get-Volume | Where-Object { \$_.FileSystemLabel -eq 'DSPICO' -and \$_.DriveType -eq 'Removable' }).DriveLetter" \
    2>/dev/null | tr -d '\r\n ')

if [ -z "$LETRA" ]; then
    echo "No veo la SD del DSpico como unidad USB." >&2
    echo "En el DS: carga roms/mass-storage.nds con el USB conectado y reintenta." >&2
    exit 1
fi

echo "SD del DSpico en ${LETRA}: — copiando $(basename "$ORIGEN") → ${DESTINO_NOMBRE}"
# Siempre por PowerShell: /mnt/<letra> puede ser un directorio fantasma si la
# unidad apareció después de arrancar WSL, y cp escribe ahí sin quejarse
# (pasó el 2026-08-05: el build nunca llegó a la SD).
WINPATH=$(wslpath -w "$(realpath "$ORIGEN")")
$PS -NoProfile -Command "Set-Location C:\\; Copy-Item -Force '$WINPATH' '${LETRA}:\\${DESTINO_NOMBRE}'" > /dev/null

# Verificar por hash, no por tamaño (dos builds pueden medir lo mismo)
HASH_LOCAL=$(md5sum "$ORIGEN" | cut -d' ' -f1 | tr 'a-z' 'A-Z')
HASH_SD=$($PS -NoProfile -Command "Set-Location C:\\; (Get-FileHash '${LETRA}:\\${DESTINO_NOMBRE}' -Algorithm MD5).Hash" 2>/dev/null | tr -d '\r\n ')
if [ "$HASH_LOCAL" != "$HASH_SD" ]; then
    echo "ERROR: el hash en la SD ($HASH_SD) no coincide con el local ($HASH_LOCAL)" >&2
    exit 1
fi

echo "Verificado (md5 $HASH_LOCAL). Ahora: expulsar la unidad ${LETRA}: en"
echo "Windows, apagar el DS, desconectar el USB, encender sin cable y cargar"
echo "${DESTINO_NOMBRE} en el DS."
