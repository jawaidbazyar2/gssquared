MERLIN32 ?= $(HOME)/src/Merlin32_v1.2_b2/MacOs/Merlin32
MACROS   ?= $(HOME)/src/Merlin32_v1.2_b2/Library
CP2      ?= $(HOME)/src/cp2_1.0.5_osx-x64_sc/cp2
SYSTEM   ?= $(HOME)/Downloads/apple_II/images/masters/prodos/PRODOS-8 v4.0.2 System.dsk

.PHONY: all clean
.DELETE_ON_ERROR:

all: masks.po masks.do

MASKS.SYSTEM: masks.s
	"$(MERLIN32)" "$(MACROS)" masks.s
	test -f $@

masks.po: SIZE = 800k
masks.do: SIZE = 140k
masks.po masks.do: MASKS.SYSTEM
	rm -f $@
	"$(CP2)" create-disk-image $@ $(SIZE) prodos
	"$(CP2)" copy "$(SYSTEM)" PRODOS $@
	"$(CP2)" add $@ MASKS.SYSTEM
	"$(CP2)" set-attr $@ type=SYS,aux=0x2000 MASKS.SYSTEM
	"$(CP2)" catalog $@

clean:
	rm -f MASKS.SYSTEM masks.po masks.do error_output.txt _FileInformation.txt \
		MASKS.SYSTEM_S01_Segment1_Output*.txt MASKS.SYSTEM_Symbols.txt
