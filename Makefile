PREFIX  = /usr
X11INC  = /usr/include
X11LIB  = /usr/lib
CAIROINC = /usr/include/cairo
FREETYPEINC = /usr/include/freetype2
INCS = -I$(X11INC) -I${CAIROINC} -I${FREETYPEINC}

CPPFLAGS = -D_DEFAULT_SOURCE -D_BSD_SOURCE -D_XOPEN_SOURCE=700L -DVERSION=\"${VERSION}\" ${XINERAMAFLAGS}
CFLAGS  = -std=c99 -pedantic -Wall -Wno-deprecated-declarations -Os ${INCS} ${CPPFLAGS}
LDFLAGS = -L$(X11LIB) -lX11 -lXrender -lcairo -lm -lXrandr

CC      = cc

SRC = sws.c drw.c util.c
OBJ = ${SRC:.c=.o}

.c.o:
	${CC} -c ${CFLAGS} $<

${OBJ}: config.h drw.h util.h

all: sws

sws: ${OBJ}
	${CC} -o $@ ${OBJ} ${LDFLAGS}

clean:
	rm -f sws

install: all
	mkdir -p $(DESTDIR)$(PREFIX)/bin
	install -m 755 sws $(DESTDIR)$(PREFIX)/bin/sws

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/sws

.PHONY: all clean install uninstall
