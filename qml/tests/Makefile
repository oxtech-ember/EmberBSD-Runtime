# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) 2026 EmberBSD contributors.

CC?=clang
OUT?=/tmp/eqml-test
CFLAGS?=-O2
WARNINGS=-std=c11 -Wall -Wextra -Werror -Wconversion -Wshadow
ROOT=..

.PHONY: test clean

test: ${OUT}/test_text ${OUT}/test_translate ${OUT}/test_eqml ${OUT}/test_input ${OUT}/test_animation ${OUT}/test_damage ${OUT}/test_layout
	${OUT}/test_text
	${OUT}/test_translate
	${OUT}/test_eqml
	${OUT}/test_input
	${OUT}/test_animation
	${OUT}/test_damage
	${OUT}/test_layout

${OUT}/test_eqml: test_eqml.c ${ROOT}/eqml.c ${ROOT}/eqml.h ${ROOT}/eqml_font8x8.h
	mkdir -p ${OUT}
	${CC} ${CFLAGS} ${WARNINGS} -I${ROOT} ${ROOT}/eqml.c test_eqml.c -o $@

${OUT}/test_input: test_input.c ${ROOT}/eqml.c ${ROOT}/eqml_input.c ${ROOT}/eqml_input.h ${ROOT}/eqml.h ${ROOT}/eqml_font8x8.h
	mkdir -p ${OUT}
	${CC} ${CFLAGS} ${WARNINGS} -I${ROOT} ${ROOT}/eqml.c ${ROOT}/eqml_input.c test_input.c -o $@

${OUT}/test_animation: test_animation.c ${ROOT}/eqml.c ${ROOT}/eqml_input.c ${ROOT}/eqml_input.h ${ROOT}/eqml.h ${ROOT}/eqml_font8x8.h
	mkdir -p ${OUT}
	${CC} ${CFLAGS} ${WARNINGS} -I${ROOT} ${ROOT}/eqml.c ${ROOT}/eqml_input.c test_animation.c -o $@

clean:
	rm -f ${OUT}/test_layout ${OUT}/test_text ${OUT}/test_translate ${OUT}/test_eqml ${OUT}/test_input ${OUT}/test_animation ${OUT}/test_damage

${OUT}/test_damage: test_damage.c ${ROOT}/eqml.c ${ROOT}/eqml_input.c ${ROOT}/eqml.h ${ROOT}/eqml_input.h ${ROOT}/eqml_font8x8.h
	mkdir -p ${OUT}
	${CC} ${CFLAGS} ${WARNINGS} -I${ROOT} ${ROOT}/eqml.c ${ROOT}/eqml_input.c test_damage.c -o $@

${OUT}/test_translate: test_translate.c ${ROOT}/eqml.c ${ROOT}/eqml_input.c ${ROOT}/eqml.h ${ROOT}/eqml_input.h ${ROOT}/eqml_font8x8.h
	mkdir -p ${OUT}
	${CC} ${CFLAGS} ${WARNINGS} -I${ROOT} ${ROOT}/eqml.c ${ROOT}/eqml_input.c test_translate.c -o $@

${OUT}/test_text: test_text.c ${ROOT}/eqml.c ${ROOT}/eqml_input.c ${ROOT}/eqml.h ${ROOT}/eqml_input.h ${ROOT}/eqml_font8x8.h
	mkdir -p ${OUT}
	${CC} ${CFLAGS} ${WARNINGS} -I${ROOT} ${ROOT}/eqml.c ${ROOT}/eqml_input.c test_text.c -o $@

${OUT}/test_layout: test_layout.c ${ROOT}/eqml.c ${ROOT}/eqml_input.c ${ROOT}/eqml.h ${ROOT}/eqml_input.h ${ROOT}/eqml_font8x8.h
	mkdir -p ${OUT}
	${CC} ${CFLAGS} ${WARNINGS} -I${ROOT} ${ROOT}/eqml.c ${ROOT}/eqml_input.c test_layout.c -o $@
