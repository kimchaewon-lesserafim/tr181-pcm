include ../test_defines.mk

TARGET = run_test
SOURCES += $(wildcard ./*.c)
OBJECTS = $(addprefix $(OBJDIR)/,$(notdir $(SOURCES:.c=.o)))

WRAP_FUNC=-Wl,--wrap=
MOCK_WRAP =  amxm_execute_function \
			 amxo_parser_save_object \
			 access tar_open tar_append_file tar_extract_all

include ../test_targets.mk
