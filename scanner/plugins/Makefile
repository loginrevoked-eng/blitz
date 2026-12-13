SUBDIRS = pagedownloader telnet

.PHONY: all clean $(SUBDIRS)
all: $(SUBDIRS)

$(SUBDIRS):
	$(MAKE) -C $@ all

clean:
	$(MAKE) -C pagedownloader clean
	$(MAKE) -C telnet clean
