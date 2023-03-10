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
#include <debug/sahtrace.h>
#include <debug/sahtrace_macros.h>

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

typedef enum {
    Disable = 0,
    Enable = 1,
    ForceEnable = 2
} pcm_auto_sync_t;

static amxb_bus_ctx_t* resolve_context(amxo_parser_t* parser);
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
static int pcm_get_auto_sync_mode(void);
static bool pcm_backup_file_exist(const char* path);
static bool pcm_should_restore(const char* name);
static amxd_status_t pcm_mark_service_action(const char* name, const char* action, const char* state);
static bool pcm_service_exist(const char* service);
static amxd_status_t pcm_add_instance(const char* service, const amxc_var_t* parameters);
static amxd_status_t pcm_fill_object_parameters(const char* mode, amxd_trans_t* trans, const amxc_var_t* parameters);
static amxd_status_t pcm_update_instance(const char* service, const char* mode, const amxc_var_t* parameters);
static pcm_auto_sync_t pcm_auto_sync_from_string(const char* mode);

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

amxd_status_t _registerSvc(UNUSED amxd_object_t* object,
                           UNUSED amxd_function_t* func,
                           amxc_var_t* args,
                           UNUSED amxc_var_t* ret) {

    amxd_status_t status = amxd_status_unknown_error;
    const cstring_t name = NULL;
    const char* path = NULL;
    amxc_var_t* data = NULL;
    amxc_var_t* info = NULL;
    amxd_object_t* service = NULL;
    amxc_var_t serv;

    when_null(args, exit);

    /* get all arguments */
    name = GET_CHAR(args, "name");
    data = amxc_var_get_path(args, "data", AMXC_VAR_FLAG_DEFAULT);
    info = amxc_var_get_path(data, "info", AMXC_VAR_FLAG_DEFAULT);

    amxc_var_init(&serv);
    amxc_var_set_type(&serv, AMXC_VAR_ID_HTABLE);
    pcm_backup_file_path(name, &serv);
    path = GETP_CHAR(&serv, "name");

    if(pcm_service_exist(name)) {
        status = pcm_update_instance(name, "Online", info);
        SAH_TRACEZ_INFO(ME, "%s is back Online", name);
    } else {
        when_failed_trace(pcm_add_instance(name, info), exit, ERROR, "Failed to add a new instance.");
        SAH_TRACEZ_INFO(ME, "Register service %s", name);
        status = amxd_status_ok;
    }

    if(pcm_backup_file_exist(path) && pcm_should_restore(name)) {
        SAH_TRACEZ_INFO(ME, "Loading Backup for %s", name);
        service = amxd_dm_findf(pcm_get_dm(), "%s.Service.%s", pcm_root_object(), name);
        status = pcm_restore_service(service);
        when_failed(status, exit);
    }

exit:
    amxc_var_clean(&serv);
    return status;
}


amxd_status_t _unregisterSvc(UNUSED amxd_object_t* object,
                             UNUSED amxd_function_t* func,
                             amxc_var_t* args,
                             UNUSED amxc_var_t* ret) {

    const char* name = GETP_CHAR(args, "name");
    amxd_status_t status = amxd_status_unknown_error;

    SAH_TRACEZ_INFO(ME, "Unregister service %s", name);
    status = pcm_update_instance(name, "Offline", NULL);
    return status;
}

amxd_status_t _ServiceConfigurationChanged(UNUSED amxd_object_t* object,
                                           UNUSED amxd_function_t* func,
                                           amxc_var_t* args,
                                           UNUSED amxc_var_t* ret) {
    amxd_status_t status = amxd_status_unknown_error;
    const char* name = GETP_CHAR(args, "name");

    int mode = pcm_get_auto_sync_mode();
    if(0 == mode) {
        status = amxd_status_ok;
    } else {
        when_str_empty(name, exit);
        SAH_TRACEZ_INFO(ME, "Configuration changed for %s. Schedule import", name);
        status = (NULL != amxc_llist_add_string(&scheduled_backups, name)) ? amxd_status_ok : amxd_status_unknown_error;
    }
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
    content = amxc_var_get_path(args, "content.upc", AMXC_VAR_FLAG_DEFAULT);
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
    char* service_name = amxd_object_get_cstring_t(service, "Name", NULL);
    char* name = amxd_object_get_cstring_t(service, "Alias", NULL);
    char* export = amxd_object_get_cstring_t(service, "ExportCallback", NULL);
    char* service_status = amxd_object_get_cstring_t(service, "ServiceStatus", NULL);
    const char* path = NULL;
    amxc_var_t ret;
    amxc_var_t exp_data;

    int amxb_rc = -1;
    amxb_bus_ctx_t* ctx = NULL;

    amxc_var_init(&ret);
    amxc_var_init(&exp_data);
    amxc_var_set_type(&exp_data, AMXC_VAR_ID_HTABLE);
    amxc_var_add_key(amxc_htable_t, &exp_data, "data", NULL);

    when_str_empty(service_name, exit);
    when_str_empty(export, exit);
    when_str_empty(service_status, exit);
    when_str_empty(name, exit);

    //Just skip the Service if it is Offline.
    when_true_status(strcmp(service_status, "Offline") == 0, exit, rc = amxd_status_ok);
    SAH_TRACEZ_INFO(ME, "Backup service %s with export function %s", service_name, export);

    ctx = amxb_be_who_has(service_name);
    when_null(ctx, exit);
    amxb_rc = amxb_call(ctx, service_name, export, NULL, &ret, 5);
    if(AMXB_STATUS_OK != amxb_rc) {
        SAH_TRACEZ_ERROR(ME, "Export %s function call failed on service %s [ret = %d]", export, service_name, amxb_rc);
        rc = pcm_mark_service_action(name, "ExportStatus", "Error");
        goto exit;
    }

    path = (strcmp(name, "pcm-manager") == 0) ? "1." : "1.args";
    amxc_var_copy(&exp_data, amxc_var_get_path(&ret, path, AMXC_VAR_FLAG_DEFAULT));

    rc = pcm_store_backup(name, &exp_data);
    pcm_mark_service_action(name, "ExportStatus", "Success");


exit:
    free(service_name);
    free(export);
    free(name);
    free(service_status);
    amxc_var_clean(&exp_data);
    amxc_var_clean(&ret);
    return rc;
}

static amxd_status_t pcm_restore_service(amxd_object_t* service) {
    amxd_status_t rc = amxd_status_unknown_error;
    char* service_name = amxd_object_get_cstring_t(service, "Name", NULL);
    char* import = amxd_object_get_cstring_t(service, "ImportCallback", NULL);
    char* name = amxd_object_get_cstring_t(service, "Alias", NULL);
    char* service_status = amxd_object_get_cstring_t(service, "ServiceStatus", NULL);
    amxc_var_t backup;
    amxc_var_t ret;
    amxb_bus_ctx_t* ctx = NULL;

    amxc_var_init(&backup);
    amxc_var_init(&ret);
    amxc_var_set_type(&backup, AMXC_VAR_ID_HTABLE);
    amxc_var_set_type(&ret, AMXC_VAR_ID_HTABLE);

    when_str_empty(service_name, exit);
    when_str_empty(import, exit);
    when_str_empty(name, exit);
    when_str_empty(service_status, exit);

    //Just skip the Service if it is Offline.
    when_true_status(strcmp(service_status, "Offline") == 0, exit, rc = amxd_status_ok);

    ctx = amxb_be_who_has(service_name);
    when_null(ctx, exit);

    when_failed(pcm_load_backup(name, &backup), exit);
    if(AMXB_STATUS_OK != amxb_call(ctx, service_name, import, &backup, &ret, 5)) {
        SAH_TRACEZ_ERROR(ME, "Execute %s on service %s failed", import, service_name);
        goto exit;
    }

    rc = pcm_mark_service_action(name, "ImportStatus", "Success");

exit:
    free(service_name);
    free(import);
    free(name);
    free(service_status);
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
        pcm_mark_service_action(service, "ExportStatus", "Error");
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
        pcm_mark_service_action(service, "ImportStatus", "Error");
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
    amxc_var_t* tmp = NULL;

    amxc_string_init(&path, 0);
    when_str_empty(service, exit);
    when_null(args, exit);

    amxc_string_setf(&path, "%s/%s.json", pcm_get_store_path(), service);
    tmp = amxc_var_add_new_key(args, "name");
    amxc_var_push(cstring_t, tmp, amxc_string_take_buffer(&path));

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

static bool pcm_backup_file_exist(const char* path) {
    bool rc = false;
    when_str_empty(path, exit);

    rc = (0 == access(path, F_OK));

exit:
    return rc;
}

static int pcm_get_auto_sync_mode(void) {
    amxd_object_t* config = amxd_dm_findf(pcm_get_dm(), "%s.Config", pcm_root_object());
    int mode = 0;
    char* mode_str = NULL;

    when_null(config, exit);

    mode_str = amxd_object_get_cstring_t(config, "AutoSync", NULL);
    when_str_empty(mode_str, exit);

    SAH_TRACEZ_INFO(ME, "AutoSync import mode %s", mode_str);

    mode = (int) pcm_auto_sync_from_string(mode_str);

exit:
    free(mode_str);
    return mode;
}

static bool pcm_should_restore(const char* name) {
    amxd_object_t* service = pcm_get_service(name);
    bool import_on_register = false;
    char* ImportStatus = NULL;
    when_null(service, exit);
    ImportStatus = amxd_object_get_cstring_t(service, "ImportStatus", NULL);

    when_str_empty(ImportStatus, exit);

    SAH_TRACEZ_INFO(ME, "ImportStatus == %s", ImportStatus);

    if(strcmp("None", ImportStatus) == 0) {
        import_on_register = true;
    }

exit:
    free(ImportStatus);
    return import_on_register;
}

static amxd_status_t pcm_mark_service_action(const char* name, const char* action, const char* state) {
    amxd_object_t* service = pcm_get_service(name);
    amxd_status_t rc = amxd_status_unknown_error;
    when_null(service, exit);
    rc = amxd_object_set_cstring_t(service, action, state);
    SAH_TRACEZ_INFO(ME, "Changing importStatus to Done");

exit:
    return rc;
}

static bool pcm_service_exist(const char* service) {
    bool rc = false;
    amxd_object_t* instance = NULL;

    when_str_empty(service, exit);

    instance = amxd_dm_findf(pcm_get_dm(), "%s.Service.%s", pcm_root_object(), service);
    rc = NULL != instance;

exit:
    return rc;
}

static amxd_status_t pcm_fill_object_parameters(const char* mode, amxd_trans_t* trans, const amxc_var_t* parameters) {
    amxd_status_t rc = amxd_status_unknown_error;
    amxc_var_t* order = NULL;

    when_str_empty(mode, exit);
    when_null(trans, exit);

    when_failed(amxd_trans_set_cstring_t(trans, "ServiceStatus", mode), exit);
    rc = amxd_status_ok;
    if(NULL != parameters) {
        rc &= amxd_trans_set_param(trans, "ImportCallback",
                                   GETP_ARG(parameters, "rpcImport"));
        rc &= amxd_trans_set_param(trans, "ExportCallback",
                                   GETP_ARG(parameters, "rpcExport"));
        rc &= amxd_trans_set_param(trans, "Name",
                                   GETP_ARG(parameters, "dmRoot"));
        order = GETP_ARG(parameters, "priority");
        if(NULL != order) {
            rc &= amxd_trans_set_param(trans, "Order", order);
        }
    }

exit:
    return rc;
}

static amxd_status_t pcm_update_instance(const char* service, const char* mode, const amxc_var_t* parameters) {
    amxd_trans_t trans;
    amxd_status_t status = amxd_trans_init(&trans);
    amxd_object_t* object = NULL;

    when_str_empty(service, exit);

    object = amxd_dm_findf(pcm_get_dm(), "%s.Service.%s", pcm_root_object(), service);
    when_null(object, exit);

    amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
    status = amxd_trans_select_object(&trans, object);
    when_failed(status, exit);

    status = pcm_fill_object_parameters(mode, &trans, parameters);
    when_failed(status, exit);

    status = amxd_trans_apply(&trans, pcm_get_dm());

exit:
    amxd_trans_clean(&trans);
    return status;
}

static amxd_status_t pcm_add_instance(const char* service, const amxc_var_t* parameters) {
    amxd_trans_t trans;
    amxd_status_t status = amxd_trans_init(&trans);

    when_str_empty(service, exit);

    status = amxd_trans_select_pathf(&trans, "%s.Service.", pcm_root_object());
    when_failed(status, exit);

    when_failed(amxd_trans_add_inst(&trans, 0, service), exit);
    when_failed(pcm_fill_object_parameters("Online", &trans, parameters), exit);

    status = amxd_trans_apply(&trans, pcm_get_dm());

exit:
    amxd_trans_clean(&trans);
    return status;
}

static pcm_auto_sync_t pcm_auto_sync_from_string(const char* mode) {
    when_str_empty(mode, exit);

    if(strcmp("Enable", mode) == 0) {
        return Enable;
    }

    if(strcmp("ForceEnable", mode) == 0) {
        return ForceEnable;
    }
exit:
    return Disable;
}

#undef ME
