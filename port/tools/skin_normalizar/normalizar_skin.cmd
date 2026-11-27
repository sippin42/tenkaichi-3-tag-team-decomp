@echo off
setlocal
rem ==== NORMALIZADOR DE SKINS (Tag Team, parte S1b) ====
rem Arrastra sobre este archivo lo que mando el modder: la CARPETA del paquete glTF, el .zip, el .gltf / .glb de adentro,
rem o una skin .pak ya hecha. Hace una skin .pak que el juego acepta, armada sobre el modelo de TU disco (tu gamedata):
rem toma de la skin solo las texturas (y que tiras usan cada textura); todo lo demas sale de tu disco.
rem Deja al lado de lo que arrastraste:  <nombre>_skin.pak  (para subir en el panel de la tienda)
rem                                      <nombre>_informe.txt  (que se conservo, que se descarto, advertencias, OK / NO, sha256)
rem No pisa nada de lo que mando el modder. Detalles: LEEME_NORMALIZAR.txt
if "%~1"=="" (
  echo.
  echo  Arrastra sobre este archivo la carpeta, el .zip, el .gltf/.glb o el .pak de la skin.
  echo.
  pause
  exit /b 2
)
set "EXE=%~dp0..\Tenkaichi3Decomp.exe"
if not exist "%EXE%" set "EXE=%~dp0Tenkaichi3Decomp.exe"
if not exist "%EXE%" (
  echo No encuentro Tenkaichi3Decomp.exe ^(esta carpeta tiene que estar dentro de la carpeta del juego^).
  pause
  exit /b 2
)
set "BT3_DATA=%~dp0..\gamedata"
if not exist "%BT3_DATA%\pzs3us1" set "BT3_DATA=%~dp0gamedata"
if not exist "%BT3_DATA%\pzs3us1" (
  echo No encuentro los datos del juego ^(la carpeta gamedata con pzs3us1^).
  pause
  exit /b 2
)
set "BT3_SKIN_NORMALIZE=%~f1"
set "BT3_SKIN_OUT=%~dpn1_skin.pak"
set "BT3_SKIN_REPORT=%~dpn1_informe.txt"
if exist "%BT3_SKIN_OUT%" del "%BT3_SKIN_OUT%"
echo Normalizando "%~nx1" ... (puede tardar unos segundos: busca el personaje entre todos los del disco)
start "" /wait /b "%EXE%"
set RC=%ERRORLEVEL%
echo.
if exist "%BT3_SKIN_REPORT%" type "%BT3_SKIN_REPORT%"
echo.
if "%RC%"=="0" (
  echo LISTO: "%BT3_SKIN_OUT%"
) else (
  echo NO se hizo la skin ^(el motivo esta arriba^).
)
echo Informe: "%BT3_SKIN_REPORT%"
pause
exit /b %RC%
