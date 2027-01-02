COMPILING COSMOE/HAIKU APPS
===========================
Once Cosmoe is installed (either [from source](COMPILING.md), or via the [cosmoe-dev package](INSTALLING.md)), you
can compile any Cosmoe/Haiku app.

Apps that use Haiku's makefile-engine should compile using make/gmake with little
or no changes.  Other apps that don't use makefile-engine may need tweaks to the
build files to find the Cosmoe headers.  Psuedocode to add these include paths:

```Makefile
# or /usr/local/include for BSD
COSMOE_INCLUDE_ROOT = /usr/include
SYSTEM_INCLUDE_PATHS += \
	$(COSMOE_INCLUDE_ROOT) \
	$(COSMOE_INCLUDE_ROOT)/config \
	$(COSMOE_INCLUDE_ROOT)/os \
	$(COSMOE_INCLUDE_ROOT)/os/app \
	$(COSMOE_INCLUDE_ROOT)/os/game \
	$(COSMOE_INCLUDE_ROOT)/os/interface \
	$(COSMOE_INCLUDE_ROOT)/os/kernel \
	$(COSMOE_INCLUDE_ROOT)/os/locale \
	$(COSMOE_INCLUDE_ROOT)/os/media \
	$(COSMOE_INCLUDE_ROOT)/os/net \
	$(COSMOE_INCLUDE_ROOT)/os/storage \
	$(COSMOE_INCLUDE_ROOT)/os/support \
	$(COSMOE_INCLUDE_ROOT)/os/translation \
	$(COSMOE_INCLUDE_ROOT)/os/be_apps/Tracker \
	$(COSMOE_INCLUDE_ROOT)/private/interface \
	$(COSMOE_INCLUDE_ROOT)/private/netservices \
	$(COSMOE_INCLUDE_ROOT)/private/shared \
	$(COSMOE_INCLUDE_ROOT)/private/support \
	$(COSMOE_INCLUDE_ROOT)/private/tracker \
	$(COSMOE_INCLUDE_ROOT)/private/interface \
	$(COSMOE_INCLUDE_ROOT)/posix \
	$(COSMOE_INCLUDE_ROOT)/libs/agg/

INCLUDES += $(foreach path, $(SYSTEM_INCLUDE_PATHS), $(addprefix -I, $(path)))

# Add $INCLUDES at the compile step, e.g.:
# $(CC) $(INCLUDES) foo.o
```