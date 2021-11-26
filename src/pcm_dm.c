/****************************************************************************
**
** SPDX-License-Identifier: BSD-2-Clause-Patent
**
** SPDX-FileCopyrightText: Copyright (c) 2021 SoftAtHome
**
** Redistribution and use in source and binary forms, with or
** without modification, are permitted provided that the following
** conditions are met:
**
** 1. Redistributions of source code must retain the above copyright
** notice, this list of conditions and the following disclaimer.
**
** 2. Redistributions in binary form must reproduce the above
** copyright notice, this list of conditions and the following
** disclaimer in the documentation and/or other materials provided
** with the distribution.
**
** Subject to the terms and conditions of this license, each
** copyright holder and contributor hereby grants to those receiving
** rights under this license a perpetual, worldwide, non-exclusive,
** no-charge, royalty-free, irrevocable (except for failure to
** satisfy the conditions of this license) patent license to make,
** have made, use, offer to sell, sell, import, and otherwise
** transfer this software, where such license applies only to those
** patent claims, already acquired or hereafter acquired, licensable
** by such copyright holder or contributor that are necessarily
** infringed by:
**
** (a) their Contribution(s) (the licensed copyrights of copyright
** holders and non-copyrightable additions of contributors, in
** source or binary form) alone; or
**
** (b) combination of their Contribution(s) with the work of
** authorship to which such Contribution(s) was added by such
** copyright holder or contributor, if, at the time the Contribution
** is added, such addition causes such combination to be necessarily
** infringed. The patent license shall not apply to any other
** combinations which include the Contribution.
**
** Except as expressly stated above, no rights or licenses from any
** copyright holder or contributor is granted under this license,
** whether expressly, by implication, estoppel or otherwise.
**
** DISCLAIMER
**
** THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND
** CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
** INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
** MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
** DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS OR
** CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
** SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
** LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF
** USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED
** AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
** LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN
** ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
** POSSIBILITY OF SUCH DAMAGE.
**
****************************************************************************/

#include <amxc/amxc.h>
#include <amxc/amxc_macros.h>
#include <amxp/amxp.h>
#include <amxd/amxd_dm.h>
#include <amxd/amxd_object.h>
#include <amxd/amxd_object_event.h>
#include <amxd/amxd_transaction.h>
#include <amxd/amxd_action.h>

#include <amxb/amxb.h>

#include <amxo/amxo.h>
#include <amxo/amxo_save.h>
#include <malloc.h>
#include "dm_pcm.h"
#define PCM_ROOT_OBJ_BASE "PersistentConfiguration"

static pcm_app_t pcm;

static amxb_bus_ctx_t* resolve_context(amxo_parser_t* parser);
static int pcm_init(amxd_dm_t* dm, amxo_parser_t* parser);
static void pcm_cleanup(void);
static int pcm_register_itself(void);
static amxd_status_t pcm_backup_service(amxd_object_t* service);
static amxd_status_t pcm_export_self_config(amxc_var_t* ret);


static inline const char* pcm_root_object(void) {
    return amxc_string_get(pcm.root_object, 0);
}

amxd_dm_t* pcm_get_dm(void) {
    return pcm.dm;
}

amxo_parser_t* PRIVATE pcm_get_parser(void) {
    return pcm.parser;
}

const char* PRIVATE pcm_get_prefix(void) {
    amxc_var_t* setting = amxo_parser_get_config(pcm_get_parser(), "prefix_");
    return amxc_var_constcast(cstring_t, setting);
}

amxb_bus_ctx_t* PRIVATE pcm_get_context(void) {
    return pcm.context;
}


int _pcm_main(int reason, amxd_dm_t* dm, amxo_parser_t* parser) {
    switch(reason) {
    case AMXO_START:
        SAH_TRACEZ_INFO(ME, "Persistent Configuration Manager started");
        pcm_init(dm, parser);
        break;
    case AMXO_STOP:
        SAH_TRACEZ_INFO(ME, "Persistent Configuration Manager stopped");
        pcm_cleanup();
        break;
    }

    return 0;
}

amxd_status_t _RegisterService(UNUSED amxd_object_t* object,
                               UNUSED amxd_function_t* func,
                               amxc_var_t* args,
                               UNUSED amxc_var_t* ret) {
    amxd_trans_t trans;
    const cstring_t name = NULL;
    amxd_status_t status = amxd_trans_init(&trans);
    amxc_var_t* order = NULL;
    when_failed(status, exit);
    when_null(args, exit);

    name = GETP_CHAR(args, "name");
    status = amxd_trans_select_pathf(&trans, "%s.Service.", pcm_root_object());
    when_failed(status, exit);

    status = amxd_trans_add_inst(&trans, 0, name);
    when_failed(status, exit);
    status &= amxd_trans_set_param(&trans, "ImportCallback",
                                   GETP_ARG(args, "importCB"));
    status &= amxd_trans_set_param(&trans, "ExportCallback",
                                   GETP_ARG(args, "exportCB"));
    order = GETP_ARG(args, "order");
    if(NULL != order) {
        status &= amxd_trans_set_param(&trans, "Order", order);
    }

    when_failed(status, exit);

    status = amxd_trans_apply(&trans, pcm_get_dm());

exit:
    amxd_trans_clean(&trans);
    return status;
}

amxd_status_t _UnregisterService(UNUSED amxd_object_t* object,
                                 UNUSED amxd_function_t* func,
                                 amxc_var_t* args,
                                 UNUSED amxc_var_t* ret) {
    amxd_trans_t trans;
    const cstring_t name = GETP_CHAR(args, "name");
    amxd_status_t status = amxd_trans_init(&trans);
    when_failed(status, exit);

    status = amxd_trans_select_pathf(&trans, "%s.Service.", pcm_root_object());
    when_failed(status, exit);

    status = amxd_trans_del_inst(&trans, 0, name);
    when_failed(status, exit);

    status = amxd_trans_apply(&trans, pcm_get_dm());

exit:
    amxd_trans_clean(&trans);
    return status;
}

amxd_status_t _Export(UNUSED amxd_object_t* object,
                      UNUSED amxd_function_t* func,
                      UNUSED amxc_var_t* args,
                      amxc_var_t* ret) {
    amxd_status_t rc = amxd_status_unknown_error;

    SAH_TRACEZ_INFO(ME, "Export %s  self configuration", pcm_root_object());
    rc = pcm_export_self_config(ret);

    return rc;
}

amxd_status_t _Import(UNUSED amxd_object_t* object,
                      UNUSED amxd_function_t* func,
                      UNUSED amxc_var_t* args,
                      UNUSED amxc_var_t* ret) {
    amxd_status_t rc = amxd_status_function_not_implemented;

    return rc;
}

amxd_status_t _Backup(UNUSED amxd_object_t* object,
                      UNUSED amxd_function_t* func,
                      UNUSED amxc_var_t* args,
                      UNUSED amxc_var_t* ret) {
    amxd_status_t rc = amxd_status_unknown_error;
    amxd_object_t* services = amxd_dm_findf(pcm_get_dm(), "%s.Service.", pcm_root_object());

    when_null(services, exit);

    amxd_object_for_each(instance, it, services) {
        amxd_object_t* service = amxc_container_of(it, amxd_object_t, it);
        rc = pcm_backup_service(service);
        when_failed(rc, exit);
    }

exit:
    return rc;
}


amxd_status_t _Restore(UNUSED amxd_object_t* object,
                       UNUSED amxd_function_t* func,
                       UNUSED amxc_var_t* args,
                       UNUSED amxc_var_t* ret) {
    amxd_status_t rc = amxd_status_function_not_implemented;

    return rc;
}

static amxb_bus_ctx_t* resolve_context(amxo_parser_t* parser) {
    amxo_connection_t* context = NULL;

    amxc_llist_iterate(it, parser->connections) {
        context = amxc_llist_it_get_data(it, amxo_connection_t, it);
        when_not_null(context, exit);
    }

exit:
    return NULL != context ? (amxb_bus_ctx_t*) context->priv : NULL;
}


static int pcm_init(amxd_dm_t* dm, amxo_parser_t* parser) {
    int ret = -1;

    pcm.dm = dm;
    pcm.parser = parser;
    pcm.context = resolve_context(parser);
    amxc_string_new(&pcm.root_object, 0);
    amxc_string_setf(pcm.root_object, "%s%s", pcm_get_prefix(), PCM_ROOT_OBJ_BASE);
    when_null(pcm.context, exit);

    ret = pcm_register_itself();

exit:
    return ret;
}

static void pcm_cleanup(void) {
    amxc_string_delete(&pcm.root_object);
    pcm.dm = NULL;
    pcm.parser = NULL;
    pcm.context = NULL;
}

static int pcm_register_itself(void) {
    int retval = -1;
    amxc_var_t args;
    amxc_var_t ret;

    amxc_var_init(&args);
    amxc_var_init(&ret);

    amxc_var_set_type(&args, AMXC_VAR_ID_HTABLE);
    amxc_var_add_new_key_cstring_t(&args, "name", pcm_root_object());

    retval = amxb_call(pcm.context, pcm_root_object(), "RegisterService", &args, &ret, 3);
    if(retval != 0) {
        SAH_TRACEZ_ERROR(ME, "Unable to register PCM for backup/restore! [%d]", retval);
    }
    amxc_var_clean(&args);
    amxc_var_clean(&ret);
    return retval;
}

static amxd_status_t pcm_backup_service(amxd_object_t* service) {
    amxd_status_t rc = amxd_status_unknown_error;
    char* service_name = amxd_object_get_cstring_t(service, "Alias", NULL);
    char* export = amxd_object_get_cstring_t(service, "ExportCallback", NULL);
    amxc_var_t ret;
    amxb_bus_ctx_t* ctx = NULL;

    amxc_var_init(&ret);

    when_str_empty(service_name, exit);
    when_str_empty(export, exit);

    ctx = amxb_be_who_has(service_name);
    when_null(ctx, exit);

    rc = (AMXB_STATUS_OK == amxb_call(ctx, service_name, export, NULL, &ret, 5))
        ? amxd_status_ok : amxd_status_unknown_error;

exit:
    free(service_name);
    free(export);
    amxc_var_clean(&ret);
    return rc;
}

static amxd_status_t pcm_export_self_config(amxc_var_t* ret) {
    amxd_status_t rc = amxd_status_unknown_error;
    amxc_var_t config;
    amxc_var_init(&config);

    when_null(ret, exit);
    amxc_var_set_type(&config, AMXC_VAR_ID_HTABLE);
    rc = amxd_status_ok;
    amxc_var_set_key(ret, "config", &config, AMXC_VAR_FLAG_COPY);

exit:
    amxc_var_clean(&config);
    return rc;
}