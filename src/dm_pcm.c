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
#include <amxm/amxm.h>
#include <string.h>
#include "dm_pcm.h"
#include "dm_pcm_mngr.h"
#include "fs_utils.h"

#define PCM_ROOT_OBJ_BASE "PersistentConfiguration"

#ifdef ME
#undef ME
#endif

#define ME "pcm"

static pcm_app_t pcm;
static amxc_llist_t scheduled_backups;

static amxb_bus_ctx_t* resolve_context(amxo_parser_t* parser);
static void pcm_backup_if_new(const char* service);
static int pcm_init(amxd_dm_t* dm, amxo_parser_t* parser);
static void pcm_cleanup(void);
static amxd_status_t pcm_backup_service(amxd_object_t* service);
static amxd_status_t pcm_restore_service(amxd_object_t* service);
static const char* pcm_get_ctrl(void);
static amxd_status_t pcm_store_backup(const char* service, const amxc_var_t* const to_store);
static amxd_status_t pcm_load_backup(const char* service, amxc_var_t* const backup);
static void pcm_backup_file_path(const char* service, amxc_var_t* const args);
static amxd_object_t* pcm_get_service(const char* name);
static void pcm_backup_scheduled_services(amxp_timer_t* timer, void* priv);

const char* pcm_root_object(void) {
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

const char* PRIVATE pcm_get_store_path(void) {
    amxc_var_t* setting = amxo_parser_get_config(pcm_get_parser(), "backup_store_path");
    return amxc_var_constcast(cstring_t, setting);
}

const char* PRIVATE pcm_get_modules_path(void) {
    amxc_var_t* setting = amxo_parser_get_config(pcm_get_parser(), "pcm_modules_path");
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
        pcm_dm_mngr_init();
        break;
    case AMXO_STOP:
        SAH_TRACEZ_INFO(ME, "Persistent Configuration Manager stopped");
        pcm_cleanup();
        amxm_close_all();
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
    SAH_TRACEZ_INFO(ME, "Register service %s", name);
    status = amxd_trans_apply(&trans, pcm_get_dm());

    pcm_backup_if_new(name);
exit:
    amxd_trans_clean(&trans);
    return status;
}

amxd_status_t _UnregisterService(UNUSED amxd_object_t* object,
                                 UNUSED amxd_function_t* func,
                                 amxc_var_t* args,
                                 UNUSED amxc_var_t* ret) {
    amxd_trans_t trans;
    const char* name = GETP_CHAR(args, "name");
    amxd_status_t status = amxd_trans_init(&trans);
    when_failed(status, exit);

    status = amxd_trans_select_pathf(&trans, "%s.Service.", pcm_root_object());
    when_failed(status, exit);

    status = amxd_trans_del_inst(&trans, 0, name);
    when_failed(status, exit);
    SAH_TRACEZ_INFO(ME, "Unregister service %s", name);
    status = amxd_trans_apply(&trans, pcm_get_dm());

exit:
    amxd_trans_clean(&trans);
    return status;
}

amxd_status_t _ServiceConfigurationChanged(UNUSED amxd_object_t* object,
                                           UNUSED amxd_function_t* func,
                                           amxc_var_t* args,
                                           UNUSED amxc_var_t* ret) {
    amxd_status_t status = amxd_status_unknown_error;
    const char* name = GETP_CHAR(args, "name");

    when_str_empty(name, exit);
    SAH_TRACEZ_INFO(ME, "Configuration changed for %s. Schedule import", name);
    status = (NULL != amxc_llist_add_string(&scheduled_backups, name)) ? amxd_status_ok : amxd_status_unknown_error;

exit:

    return status;
}

/**
 *  Example implementation of custom Import which could overwrite one from mod_pcm_svc
 *  Preferably this function as Export should be placed in separate module
 *  but for having simple example was put directly in plugin *
 */
amxd_status_t _Import(UNUSED amxd_object_t* object,
                      UNUSED amxd_function_t* func,
                      amxc_var_t* args,
                      UNUSED amxc_var_t* ret) {
    amxd_trans_t trans;
    amxd_status_t rc = amxd_status_unknown_error;
    amxc_var_t* content = NULL;
    amxc_var_t* security = NULL;

    amxd_trans_init(&trans);
    when_null(args, exit);
    content = amxc_var_get_path(args, "content.pcm", AMXC_VAR_FLAG_DEFAULT);
    security = amxc_var_get_key(content,
                                "X_PRPL-COM_PersistentConfiguration.Config.Security.",
                                AMXC_VAR_FLAG_DEFAULT);
    when_null(security, exit);

    when_failed(amxd_trans_select_pathf(&trans, "%s.Config.Security.", pcm_root_object()), exit);
    when_failed(amxd_trans_set_param(&trans, "EncryptUserFile", GETP_ARG(security, "EncryptUserFile")), exit);

    rc = amxd_trans_apply(&trans, pcm_get_dm());

exit:
    amxd_trans_clean(&trans);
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
    amxd_status_t rc = amxd_status_unknown_error;
    amxd_object_t* services = amxd_dm_findf(pcm_get_dm(), "%s.Service.", pcm_root_object());

    when_null(services, exit);

    amxd_object_for_each(instance, it, services) {
        amxd_object_t* service = amxc_container_of(it, amxd_object_t, it);
        rc = pcm_restore_service(service);
        when_failed(rc, exit);
    }

exit:
    return rc;
}

amxd_status_t _check_is_empty_or_in(amxd_object_t* object,
                                    amxd_param_t* param,
                                    amxd_action_t reason,
                                    const amxc_var_t* const args,
                                    amxc_var_t* const retval,
                                    void* priv) {
    amxd_status_t status = amxd_status_unknown_error;

    status = amxd_action_param_check_is_in(object, param, reason,
                                           args, retval, priv);

    if(status != amxd_status_ok) {
        char* input = amxc_var_dyncast(cstring_t, args);
        if((input == NULL) || (*input == 0)) {
            status = amxd_status_ok;
        }
        free(input);
    }

    return status;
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

    if(!directory_exist(pcm_get_store_path())) {
        (void) mkdir_p(pcm_get_store_path());
    }

    when_null(pcm.context, exit);
    amxc_llist_init(&scheduled_backups);
    ret = amxp_timer_new(&pcm.scheduler, pcm_backup_scheduled_services, NULL);
    amxp_timer_set_interval(pcm.scheduler, CHECK_SCHEDULED_SERVICES);
    amxp_timer_start(pcm.scheduler, CHECK_SCHEDULED_SERVICES);

exit:
    return ret;
}

static void pcm_cleanup(void) {
    amxc_string_delete(&pcm.root_object);
    amxp_timer_stop(pcm.scheduler);
    amxp_timer_delete(&pcm.scheduler);
    amxc_llist_clean(&scheduled_backups, amxc_string_list_it_free);
    pcm.dm = NULL;
    pcm.parser = NULL;
    pcm.context = NULL;
}

static void pcm_backup_scheduled_services(UNUSED amxp_timer_t* timer, UNUSED void* priv) {
    amxc_llist_for_each(iter, &scheduled_backups) {
        amxc_string_t* service = amxc_container_of(iter, amxc_string_t, it);
        amxc_llist_it_take(iter);
        if(NULL != service) {
            SAH_TRACEZ_INFO(ME, "Backup service %s", amxc_string_get(service, 0));
            amxd_object_t* service_object = pcm_get_service(amxc_string_get(service, 0));
            (void) pcm_backup_service(service_object);
        }
        amxc_string_list_it_free(iter);
    }
}

static amxd_status_t pcm_backup_service(amxd_object_t* service) {
    amxd_status_t rc = amxd_status_unknown_error;
    char* service_name = amxd_object_get_cstring_t(service, "Alias", NULL);
    char* export = amxd_object_get_cstring_t(service, "ExportCallback", NULL);
    amxc_var_t ret;
    int amxb_rc = -1;
    amxb_bus_ctx_t* ctx = NULL;

    amxc_var_init(&ret);

    when_str_empty(service_name, exit);
    when_str_empty(export, exit);

    SAH_TRACEZ_INFO(ME, "Backup service %s with export function %s", service_name, export);

    ctx = amxb_be_who_has(service_name);
    when_null(ctx, exit);
    amxb_rc = amxb_call(ctx, service_name, export, NULL, &ret, 5);
    if(AMXB_STATUS_OK != amxb_rc) {
        SAH_TRACEZ_ERROR(ME, "Export %s function call failed on service %s [ret = %d]", export, service_name, amxb_rc);
        goto exit;
    }

    rc = pcm_store_backup(service_name, &ret);

exit:
    free(service_name);
    free(export);
    amxc_var_clean(&ret);
    return rc;
}

static amxd_status_t pcm_restore_service(amxd_object_t* service) {
    amxd_status_t rc = amxd_status_unknown_error;
    char* service_name = amxd_object_get_cstring_t(service, "Alias", NULL);
    char* import = amxd_object_get_cstring_t(service, "ImportCallback", NULL);
    amxc_var_t backup;
    amxc_var_t ret;
    amxb_bus_ctx_t* ctx = NULL;

    amxc_var_init(&backup);
    amxc_var_init(&ret);
    amxc_var_set_type(&backup, AMXC_VAR_ID_HTABLE);
    amxc_var_set_type(&ret, AMXC_VAR_ID_HTABLE);

    when_str_empty(service_name, exit);
    when_str_empty(import, exit);

    ctx = amxb_be_who_has(service_name);
    when_null(ctx, exit);

    when_failed(pcm_load_backup(service_name, &backup), exit);
    if(AMXB_STATUS_OK != amxb_call(ctx, service_name, import, &backup, &ret, 5)) {
        SAH_TRACEZ_ERROR(ME, "Execute %s on service %s failed", import, service_name);
        goto exit;
    }

    rc = amxd_status_ok;

exit:
    free(service_name);
    free(import);
    amxc_var_clean(&backup);
    amxc_var_clean(&ret);
    return rc;
}

static amxd_status_t pcm_store_backup(const char* service, const amxc_var_t* const to_store) {
    amxd_status_t rc = amxd_status_unknown_error;
    const char* pcm_ctrl = pcm_get_ctrl();
    amxc_var_t data;
    amxc_var_t ret;
    amxc_var_t* content = NULL;
    amxc_var_t* content_to_store = NULL;

    amxc_var_init(&data);
    amxc_var_init(&ret);

    when_str_empty(service, exit);
    when_str_empty(pcm_ctrl, exit);
    when_null(to_store, exit);

    content_to_store = amxc_var_get_first(to_store);
    when_null(content_to_store, exit);

    amxc_var_set_type(&data, AMXC_VAR_ID_HTABLE);
    pcm_backup_file_path(service, &data);
    content = amxc_var_add_key(amxc_htable_t, &data, "content", NULL);
    amxc_var_copy(content, content_to_store);
    rc = amxd_status_ok;

    if(0 != amxm_execute_function(pcm_ctrl, MOD_PCM_CTRL, "store-backup", &data, &ret)) {
        rc = amxd_status_invalid_function;
        SAH_TRACEZ_ERROR(ME, "Cannot execute ctrl %s function store-backup", pcm_ctrl);
    }

exit:
    amxc_var_clean(&ret);
    amxc_var_clean(&data);
    return rc;
}

static amxd_status_t pcm_load_backup(const char* service, amxc_var_t* const backup) {
    amxd_status_t rc = amxd_status_unknown_error;
    const char* pcm_ctrl = pcm_get_ctrl();
    amxc_var_t data;

    amxc_var_init(&data);
    when_str_empty(service, exit);
    when_str_empty(pcm_ctrl, exit);

    amxc_var_set_type(&data, AMXC_VAR_ID_HTABLE);
    pcm_backup_file_path(service, &data);
    rc = amxd_status_ok;

    if(0 != amxm_execute_function(pcm_ctrl, MOD_PCM_CTRL, "load-backup", &data, backup)) {
        rc = amxd_status_invalid_function;
        SAH_TRACEZ_ERROR(ME, "Cannot execute ctrl %s function load-backup", pcm_ctrl);
    }

exit:
    amxc_var_clean(&data);
    return rc;
}

static const char* pcm_get_ctrl(void) {
    amxd_object_t* instance = amxd_dm_findf(pcm_get_dm(), "%s.", pcm_root_object());
    const amxc_var_t* pmc_ctrl = amxd_object_get_param_value(instance, PCM_CTRL);

    return GET_CHAR(pmc_ctrl, NULL);
}

static void pcm_backup_file_path(const char* service, amxc_var_t* const args) {
    amxc_string_t path;

    amxc_string_init(&path, 0);
    when_str_empty(service, exit);
    when_null(args, exit);

    amxc_string_setf(&path, "%s/%s.json", pcm_get_store_path(), service);
    amxc_var_add_key(cstring_t, args, "name", amxc_string_get(&path, 0));

exit:
    amxc_string_clean(&path);
    return;
}

static amxd_object_t* pcm_get_service(const char* name) {
    amxd_object_t* service = NULL;
    amxd_object_t* services = amxd_dm_findf(pcm_get_dm(), "%s.Service.", pcm_root_object());

    when_str_empty(name, exit);
    when_null(services, exit);

    amxd_object_for_each(instance, it, services) {
        amxd_object_t* svc = amxc_container_of(it, amxd_object_t, it);
        char* alias = amxd_object_get_cstring_t(svc, "Alias", NULL);
        if((NULL != alias) && (0 == strcmp(alias, name))) {
            service = svc;
            free(alias);
            goto exit;
        }
        free(alias);
    }

exit:
    return service;
}

static void pcm_backup_if_new(const char* service) {
    amxc_var_t serv;
    const char* path = NULL;

    amxc_var_init(&serv);
    amxc_var_set_type(&serv, AMXC_VAR_ID_HTABLE);

    pcm_backup_file_path(service, &serv);
    path = GETP_CHAR(&serv, "name");

    if((NULL != path) && (0 != access(path, F_OK))) {
        SAH_TRACEZ_INFO(ME, "No stored configuration for new service %s. Backup it", service);
        amxc_llist_add_string(&scheduled_backups, service);
    }
    amxc_var_clean(&serv);
}


#undef ME