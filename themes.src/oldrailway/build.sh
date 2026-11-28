#!/bin/bash
# Build the Old Railway theme and install it into simutrans/themes.

mkdir -p ../../simutrans/themes/fonts
cp ../fonts/* ../../simutrans/themes/fonts/

rm -rf *.pak
../../build/default/makeobj-extended/makeobj-extended pak oldrailway.pak oldrailway.dat
../../build/default/makeobj-extended/makeobj-extended pak oldrailway-large.pak oldrailway-large.dat
mv *.pak ../../simutrans/themes
cp *.tab ../../simutrans/themes
