@echo off
rem Accesorios BT3: comprueba las piezas de todas las carpetas (doble clic).
rem Usa el Python que viene en la carpeta "herramientas" (no hace falta instalar nada).
setlocal
title Comprobar accesorios BT3
pushd "%~dp0"
if not exist "herramientas\python\python.exe" goto sinpython
"herramientas\python\python.exe" -I -B "herramientas\comprobar.py"
goto fin
:sinpython
echo.
echo  No encuentro la carpeta "herramientas".
echo  Primero descomprimi el .zip entero (clic derecho en el .zip, "Extraer todo")
echo  y despues hace doble clic en COMPROBAR.bat ADENTRO de la carpeta descomprimida.
:fin
popd
echo.
pause
