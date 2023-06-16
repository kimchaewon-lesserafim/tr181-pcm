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
#include "dm_pcm_service.h"
#include "fs_utils.h"
#include "dm_pcm_crypt.h"

#define PCM_ROOT_OBJ_BASE "PersistentConfiguration"
#define STR_EMPTY(x) (x) == NULL || (x)[0] == '\0'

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
static void set_state_of(const char* parameter, const char* state);
static void pcm_backup_scheduled_services(amxp_timer_t* timer, void* priv);
static int pcm_get_auto_sync_mode(void);
static bool pcm_backup_file_exist(const char* path);
static bool pcm_should_restore(const char* name);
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

const char* PRIVATE pcm_get_store_path(bool usersetting) {
    const char* path = (usersetting)? "user_backup_path" : "backup_store_path";
    amxc_var_t* setting = amxo_parser_get_config(pcm_get_parser(), path);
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
                           amxc_var_t* ret) {

    amxd_status_t status = amxd_status_unknown_error;
    const cstring_t name = NULL;
    const char* path = NULL;
    bool usersetting = false;
    amxc_var_t* data = NULL;
    amxc_var_t* info = NULL;
    amxc_var_t service;

    amxc_var_set_type(ret, AMXC_VAR_ID_HTABLE);

    amxc_var_init(&service);
    amxc_var_set_type(&service, AMXC_VAR_ID_HTABLE);

    when_null(args, exit);

    name = GET_CHAR(args, "name");
    data = GET_ARG(args, "data");
    info = GET_ARG(data, "info");

    if(pcm_service_exist(name)) {
        status = pcm_update_instance(name, "Online", info);
        SAH_TRACEZ_INFO(ME, "%s is back Online", name);
    } else {
        when_failed_trace(pcm_add_instance(name, info), exit, ERROR, "Failed to add a new instance.");
        SAH_TRACEZ_INFO(ME, "Register service %s", name);
        status = amxd_status_ok;
    }

    pcm_backup_file_path(name, &service, usersetting);
    path = GET_CHAR(&service, "name");

    if(pcm_backup_file_exist(path) && pcm_should_restore(name)) {
        SAH_TRACEZ_INFO(ME, "Loading Backup for %s", name);
        pcm_load_backup(name, ret, usersetting);
    }


exit:
    amxc_var_clean(&service);
    return status;
}


amxd_status_t _unregisterSvc(UNUSED amxd_object_t* object,
                             UNUSED amxd_function_t* func,
                             amxc_var_t* args,
                             UNUSED amxc_var_t* ret) {

    const char* name = GET_CHAR(args, "name");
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
    const char* name = GET_CHAR(args, "name");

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
                      amxc_var_t* args,
                      UNUSED amxc_var_t* ret) {
    amxd_status_t rc = amxd_status_unknown_error;
    amxd_object_t* services = NULL;
    amxd_object_t* security = NULL;
    const char* path = NULL;
    char* base64_key = NULL;
    bool usersetting;
    uint16_t executed_func = 0;
    uint16_t failed_func = 0;
    const char* state = "Error";

    set_state_of("BackupStatus", "OnGoing");

    services = amxd_dm_findf(pcm_get_dm(), "%s.Service.", pcm_root_object());
    security = amxd_dm_findf(pcm_get_dm(), "%s.Config.Security.", pcm_root_object());
    usersetting = GET_BOOL(args, "usersetting");

    when_null(services, exit);
    when_null(security, exit);

    amxd_object_for_each(instance, it, services) {
        amxd_object_t* service = amxc_container_of(it, amxd_object_t, it);
        failed_func += pcm_backup_service(service, usersetting);
        executed_func++;
    }

    if(failed_func == 0) {
        state = "Success";
    } else if(failed_func < executed_func) {
        state = "PartialSuccess";
    }

    if(usersetting) {
        path = pcm_get_store_path(usersetting);
        if(amxd_object_get_value(bool, security, "EncryptUserFile", NULL)) {
            base64_key = amxd_object_get_value(cstring_t, security, "EncryptKey", NULL);
            pcm_encrypt_dir(path, base64_key);
            free(base64_key);
        }
        if(!pcm_tar_create(path)) {
            SAH_TRACEZ_ERROR(ME, "Failed to create a tarball file");
            state = "Error";
            goto exit;
        }
    }
    rc = amxd_status_ok;

exit:
    set_state_of("BackupStatus", state);
    return rc;
}


amxd_status_t _Restore(UNUSED amxd_object_t* object,
                       UNUSED amxd_function_t* func,
                       amxc_var_t* args,
                       UNUSED amxc_var_t* ret) {
    amxd_status_t rc = amxd_status_unknown_error;
    amxd_object_t* services = NULL;
    amxd_object_t* security = NULL;
    const char* path = NULL;
    char* base64_key = NULL;
    bool usersetting;
    uint16_t executed_func = 0;
    uint16_t failed_func = 0;
    const char* state = "Error";

    set_state_of("RestoreStatus", "OnGoing");

    services = amxd_dm_findf(pcm_get_dm(), "%s.Service.", pcm_root_object());
    security = amxd_dm_findf(pcm_get_dm(), "%s.Config.Security.", pcm_root_object());
    usersetting = GET_BOOL(args, "usersetting");

    when_null(services, exit);
    when_null(security, exit);

    if(usersetting) {
        path = pcm_get_store_path(usersetting);
        pcm_tar_extract(path);
        if(amxd_object_get_value(bool, security, "EncryptUserFile", NULL)) {
            base64_key = amxd_object_get_value(cstring_t, security, "EncryptKey", NULL);
            pcm_decrypt_dir(path, base64_key);
            free(base64_key);
        }
    }

    amxd_object_for_each(instance, it, services) {
        amxd_object_t* service = amxc_container_of(it, amxd_object_t, it);
        failed_func += pcm_restore_service(service, usersetting);
        executed_func++;
    }

    if(failed_func == 0) {
        state = "Success";
    } else if(failed_func < executed_func) {
        state = "PartialSuccess";
    }

    rc = amxd_status_ok;

exit:
    set_state_of("RestoreStatus", state);
    return rc;
}

amxd_status_t _SetActionStatus(amxd_object_t* object,
                               UNUSED amxd_function_t* func,
                               amxc_var_t* args,
                               UNUSED amxc_var_t* ret) {
    amxd_status_t rc = amxd_status_unknown_error;
    const char* service_name = amxd_object_get_name(object, AMXD_OBJECT_NAMED);
    const char* action_status = GET_CHAR(args, "ActionStatus");
    const char* state = GET_CHAR(args, "State");

    if(STR_EMPTY(service_name) || STR_EMPTY(action_status) || STR_EMPTY(state)) {
        SAH_TRACEZ_ERROR(ME, "Invalid argument");
        goto exit;
    }

    rc = pcm_mark_service_action(service_name, action_status, state);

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
    bool usersetting = false;
    pcm.dm = dm;
    pcm.parser = parser;
    pcm.context = resolve_context(parser);
    amxc_string_new(&pcm.root_object, 0);
    amxc_string_setf(pcm.root_object, "%s%s", pcm_get_prefix(), PCM_ROOT_OBJ_BASE);

    if(!directory_exist(pcm_get_store_path(usersetting))) {
        (void) mkdir_p(pcm_get_store_path(usersetting));
    }

    if(!directory_exist(pcm_get_store_path(!usersetting))) {
        (void) mkdir_p(pcm_get_store_path(!usersetting));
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
            (void) pcm_backup_service(service_object, false);
        }
        amxc_string_list_it_free(iter);
    }
}

const char* PRIVATE pcm_get_ctrl(void) {
    amxd_object_t* instance = amxd_dm_findf(pcm_get_dm(), "%s.", pcm_root_object());
    const amxc_var_t* pmc_ctrl = amxd_object_get_param_value(instance, PCM_CTRL);

    return GET_CHAR(pmc_ctrl, NULL);
}

void PRIVATE pcm_backup_file_path(const char* service, amxc_var_t* const args, bool usersetting) {
    amxc_string_t path;
    amxc_var_t* tmp = NULL;

    amxc_string_init(&path, 0);
    when_str_empty(service, exit);
    when_null(args, exit);

    switch(pcm_get_file_type()) {
    case pcm_filetype_json:
        amxc_string_setf(&path, "%s/%s.json", pcm_get_store_path(usersetting), service);
        break;
    case pcm_filetype_xml:
        amxc_string_setf(&path, "%s/%s.xml", pcm_get_store_path(usersetting), service);
        break;
    default:
        SAH_TRACEZ_ERROR(ME, "Invalid file type");
        goto exit;
    }

    tmp = amxc_var_add_new_key(args, "name");
    amxc_var_push(cstring_t, tmp, amxc_string_take_buffer(&path));

exit:
    amxc_string_clean(&path);
    return;
}

amxd_object_t* PRIVATE pcm_get_service(const char* name) {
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

pcm_filetype_t PRIVATE pcm_get_file_type(void) {
    pcm_filetype_t ret = pcm_filetype_json;
    amxd_object_t* config = amxd_dm_findf(pcm_get_dm(), "%s.Config", pcm_root_object());
    char* file_type_str = NULL;

    when_null(config, exit);

    file_type_str = amxd_object_get_cstring_t(config, "BackupFileType", NULL);
    when_str_empty(file_type_str, exit);
    SAH_TRACEZ_INFO(ME, "File format of backup files is %s", file_type_str);
    if(strcmp("JSON", file_type_str) == 0) {
        ret = pcm_filetype_json;
        goto exit;
    }

    if(strcmp("XML", file_type_str) == 0) {
        ret = pcm_filetype_xml;
        goto exit;
    }

exit:
    free(file_type_str);
    return ret;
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

static void set_state_of(const char* parameter, const char* state) {
    amxd_trans_t transaction;
    amxd_trans_init(&transaction);

    when_str_empty_trace(parameter, exit, ERROR, "Invalid argument");
    when_str_empty_trace(state, exit, ERROR, "Invalid argument");

    amxd_trans_select_pathf(&transaction, "%s", pcm_root_object());
    amxd_trans_set_attr(&transaction, amxd_tattr_change_ro, true);
    amxd_trans_set_value(cstring_t, &transaction, parameter, state);
    if(amxd_status_ok != amxd_trans_apply(&transaction, pcm_get_dm())) {
        SAH_TRACEZ_ERROR(ME, "Failed to apply the transaction %s -> %s", parameter, state);
    }

exit:
    amxd_trans_clean(&transaction);
    return;
}

#undef ME
