/****************************************************************************
**
** SPDX-License-Identifier: BSD-2-Clause-Patent
**
** SPDX-FileCopyrightText: Copyright (c) 2023 SoftAtHome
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
#include <amxm/amxm.h>
#include <debug/sahtrace.h>
#include <debug/sahtrace_macros.h>

#include <malloc.h>
#include <stdio.h>
#include <string.h>

#include "dm_pcm_service.h"
#include "dm_pcm.h"
#include "dm_pcm_mngr.h"
#include "fs_utils.h"
#include "dm_pcm_crypt.h"

#define PCMTAR_NAME "user_backup.tar"
#define ME "pcm"

static amxd_status_t backup_file_del_instance(amxd_object_t* inst);
static amxd_status_t pcm_store_backup(const char* service, const amxc_var_t* const to_store, bool usersetting);
static const char* pcm_mod_names[pcm_mod_max] = { "pcm-ctrl-json", "pcm-ctrl-xml"};

amxd_status_t pcm_backup_service(amxd_object_t* service, bool usersetting) {
    amxd_status_t rc = amxd_status_unknown_error;
    char* service_name = amxd_object_get_value(cstring_t, service, "Name", NULL);
    char* name = amxd_object_get_value(cstring_t, service, "Alias", NULL);
    char* export = amxd_object_get_value(cstring_t, service, "ExportCallback", NULL);
    char* service_status = amxd_object_get_value(cstring_t, service, "ServiceStatus", NULL);
    const char* path = NULL;
    amxc_var_t ret;
    amxc_var_t exp_data;
    amxb_bus_ctx_t* ctx = NULL;
    amxc_var_t export_args;

    amxc_var_init(&ret);
    amxc_var_init(&exp_data);
    amxc_var_init(&export_args);
    amxc_var_set_type(&exp_data, AMXC_VAR_ID_HTABLE);
    amxc_var_set_type(&export_args, AMXC_VAR_ID_HTABLE);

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

    amxc_var_add_key(bool, &export_args, "usersetting", usersetting);
    amxc_var_add_key(bool, &export_args, "changed", true);

    if(AMXB_STATUS_OK != amxb_call(ctx, service_name, export, &export_args, &ret, 5)) {
        SAH_TRACEZ_ERROR(ME, "Export %s function call failed on service %s", export, service_name);
        pcm_mark_service_action(name, "ExportStatus", "Error");
        goto exit;
    }

    path = (strstr(name, "pcm-manager") != NULL) ? "1." : "1.args";
    amxc_var_copy(&exp_data, amxc_var_get_path(&ret, path, AMXC_VAR_FLAG_DEFAULT));

    if(AMXB_STATUS_OK != pcm_store_backup(name, &exp_data, usersetting)) {
        SAH_TRACEZ_ERROR(ME, "Store backup file for %s failed", service_name);
        pcm_mark_service_action(name, "ExportStatus", "Error");
        goto exit;
    }

    pcm_mark_service_action(name, "ExportStatus", "Success");
    rc = amxd_status_ok;

exit:
    free(service_name);
    free(export);
    free(name);
    free(service_status);
    amxc_var_clean(&exp_data);
    amxc_var_clean(&ret);
    amxc_var_clean(&export_args);
    return rc;
}

amxd_status_t pcm_restore_service(amxd_object_t* service, bool usersetting) {
    amxd_status_t rc = amxd_status_unknown_error;
    char* service_name = amxd_object_get_value(cstring_t, service, "Name", NULL);
    char* import = amxd_object_get_value(cstring_t, service, "ImportCallback", NULL);
    char* name = amxd_object_get_value(cstring_t, service, "Alias", NULL);
    char* service_status = amxd_object_get_value(cstring_t, service, "ServiceStatus", NULL);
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

    if(AMXB_STATUS_OK != pcm_load_backup(name, &backup, usersetting)) {
        SAH_TRACEZ_ERROR(ME, "Store backup file for %s failed", service_name);
        pcm_mark_service_action(name, "ImportStatus", "Error");
        goto exit;
    }

    if(AMXB_STATUS_OK != amxb_call(ctx, service_name, import, &backup, &ret, 5)) {
        SAH_TRACEZ_ERROR(ME, "Execute %s on service %s failed", import, service_name);
        pcm_mark_service_action(name, "ImportStatus", "Error");
        goto exit;
    }

    pcm_mark_service_action(name, "ImportStatus", "Success");
    rc = amxd_status_ok;

exit:
    free(service_name);
    free(import);
    free(name);
    free(service_status);
    amxc_var_clean(&backup);
    amxc_var_clean(&ret);
    return rc;
}

amxd_status_t pcm_mark_service_action(const char* name, const char* action, const char* state) {
    amxd_status_t rc = amxd_status_unknown_error;
    amxd_trans_t transaction;

    amxd_trans_init(&transaction);

    when_str_empty(name, exit);
    when_str_empty(action, exit);
    when_str_empty(state, exit);

    SAH_TRACEZ_INFO(ME, "Changing Service.%s.%s to %s", name, action, state);

    amxd_trans_select_pathf(&transaction, "%s.Service.%s", pcm_root_object(), name);
    amxd_trans_set_value(cstring_t, &transaction, action, state);
    rc = amxd_trans_apply(&transaction, pcm_get_dm());

exit:
    amxd_trans_clean(&transaction);
    return rc;
}

amxd_status_t pcm_load_backup(const char* filename, amxc_var_t* const backup, bool usersetting) {
    amxd_status_t rc = amxd_status_unknown_error;
    const char* pcm_ctrl = pcm_get_ctrl();
    amxc_var_t data;
    const char* file_path = NULL;

    SAH_TRACEZ_INFO(ME, "Loading Backup for %s", filename);

    amxc_var_init(&data);
    when_str_empty(filename, exit);
    when_str_empty(pcm_ctrl, exit);

    amxc_var_set_type(&data, AMXC_VAR_ID_HTABLE);
    pcm_backup_file_path(filename, &data, usersetting);
    file_path = GET_CHAR(&data, "name");
    if(!file_exist(file_path)) {
        SAH_TRACEZ_WARNING(ME, "%s : No such file or directory", file_path);
        rc = amxd_status_file_not_found;
        goto exit;
    }

    if(0 != amxm_execute_function(pcm_ctrl, pcm_mod_names[pcm_get_file_type()], "load-backup", &data, backup)) {
        SAH_TRACEZ_ERROR(ME, "Cannot execute ctrl %s function load-backup", pcm_ctrl);
        goto exit;
    }
    rc = amxd_status_ok;

exit:
    amxc_var_clean(&data);
    return rc;
}

bool prepare_usersetting_backup(amxc_var_t* results) {
    bool ret_val = false;
    amxd_object_t* security = NULL;
    amxd_object_t* root_obj = NULL;
    const char* path = NULL;
    const char* file_name = NULL;
    int max_backup_entries = 0;
    int number_of_entries = 0;

    root_obj = amxd_dm_findf(pcm_get_dm(), "%s", pcm_root_object());
    security = amxd_dm_findf(pcm_get_dm(), "%s.Config.Security.", pcm_root_object());
    when_null(security, exit);
    when_null(root_obj, exit);

    path = pcm_get_store_path(true);
    if(amxd_object_get_value(bool, security, "EncryptUserFile", NULL)) {
        char* base64_key = NULL;
        base64_key = amxd_object_get_value(cstring_t, security, "EncryptKey", NULL);
        pcm_encrypt_dir(path, base64_key);
        free(base64_key);
    }

    when_failed_trace(pcm_add_backup_file(PCMTAR_NAME, results), exit, ERROR, "Failed to add new BackupFile instance");
    file_name = GET_CHAR(results, "FileName");
    if(!pcm_tar_create(path, file_name)) {
        SAH_TRACE_ERROR("Failed to create a tarball file");
    }

    max_backup_entries = amxd_object_get_value(int32_t, root_obj, "MaxBackupFileNumberOfEntries", NULL);
    number_of_entries = amxd_object_get_value(int32_t, root_obj, "BackupFileNumberOfEntries", NULL);
    check_backup_file_limit(max_backup_entries, number_of_entries);
    ret_val = true;

exit:
    return ret_val;
}

amxd_status_t pcm_add_backup_file(const char* filename, amxc_var_t* results) {
    amxc_ts_t now;
    amxd_trans_t trans;
    char* prefix = NULL;
    amxc_string_t date_filename;
    amxd_status_t ret = amxd_status_unknown_error;
    char* alias = NULL;

    amxc_ts_now(&now);
    amxc_string_init(&date_filename, 0);
    amxd_trans_init(&trans);

    when_str_empty_trace(filename, exit, ERROR, "filename argument is empty");
    when_null_trace(results, exit, ERROR, "results argument is null");

    prefix = (char*) malloc(36 * sizeof(char));
    amxc_ts_format(&now, prefix, 36);
    amxc_string_setf(&date_filename, "%s_%s", prefix, filename);

    ret = amxd_trans_select_pathf(&trans, "%s.BackupFile.", pcm_root_object());
    when_failed(ret, exit);

    when_failed(amxd_trans_add_inst(&trans, 0, NULL), exit);
    when_failed(amxd_trans_set_value(amxc_ts_t, &trans, "CreationDate", &now), exit);
    when_failed(amxd_trans_set_value(cstring_t, &trans, "FileName", amxc_string_get(&date_filename, 0)), exit);
    ret = amxd_trans_apply(&trans, pcm_get_dm());

    alias = amxd_object_get_value(cstring_t, trans.current, "Alias", NULL);
    amxc_var_set_type(results, AMXC_VAR_ID_HTABLE);
    amxc_var_add_key(cstring_t, results, "Alias", alias);
    amxc_var_add_key(amxc_ts_t, results, "CreationDate", &now);
    amxc_var_add_key(cstring_t, results, "FileName", amxc_string_get(&date_filename, 0));

exit:
    free(prefix);
    free(alias);
    amxd_trans_clean(&trans);
    amxc_string_clean(&date_filename);
    return ret;
}

bool prepare_usersetting_restore(const char* alias) {
    bool ret_val = false;
    amxd_object_t* security = NULL;
    amxd_object_t* backup_file = NULL;
    char* file_name = NULL;
    const char* path = NULL;

    security = amxd_dm_findf(pcm_get_dm(), "%s.Config.Security.", pcm_root_object());
    backup_file = amxd_dm_findf(pcm_get_dm(), "%s.BackupFile.%s.", pcm_root_object(), alias);
    when_null_trace(security, exit, ERROR, "Secutity object not found");
    when_null_trace(backup_file, exit, ERROR, "BackupFile.%s template object not found", alias);

    path = pcm_get_store_path(true);
    file_name = amxd_object_get_value(cstring_t, backup_file, "FileName", NULL);
    if(!pcm_tar_extract(path, file_name)) {
        SAH_TRACEZ_ERROR(ME, "Failed to extract the tarball file");
        goto exit;
    }

    if(amxd_object_get_value(bool, security, "EncryptUserFile", NULL)) {
        char* base64_key = NULL;
        base64_key = amxd_object_get_value(cstring_t, security, "EncryptKey", NULL);
        pcm_decrypt_dir(path, base64_key);
        free(base64_key);
    }

    ret_val = true;

exit:
    free(file_name);
    return ret_val;
}

static amxd_status_t pcm_store_backup(const char* service, const amxc_var_t* const to_store, bool usersetting) {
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
    pcm_backup_file_path(service, &data, usersetting);
    amxc_var_add_key(bool, &data, "beautify", true);
    content = amxc_var_add_key(amxc_htable_t, &data, "content", NULL);
    amxc_var_move(content, content_to_store);

    if(0 != amxm_execute_function(pcm_ctrl, pcm_mod_names[pcm_get_file_type()], "store-backup", &data, &ret)) {
        SAH_TRACEZ_ERROR(ME, "Cannot execute ctrl %s function store-backup", pcm_ctrl);
        goto exit;
    }
    rc = amxd_status_ok;

exit:
    amxc_var_clean(&ret);
    amxc_var_clean(&data);
    return rc;
}

static amxd_status_t backup_file_del_instance(amxd_object_t* inst) {
    amxd_trans_t trans;
    amxd_status_t status = amxd_trans_init(&trans);

    when_null(inst, exit);

    status = amxd_trans_select_pathf(&trans, "%s.BackupFile.", pcm_root_object());
    when_failed(status, exit);

    when_failed(amxd_trans_del_inst(&trans, amxd_object_get_index(inst), NULL), exit);
    status = amxd_trans_apply(&trans, pcm_get_dm());
exit:
    amxd_trans_clean(&trans);
    return status;
}

void check_backup_file_limit(int max_backup_entries, int number_of_entries) {
    char* filename = NULL;
    amxd_object_t* backup_files = NULL;

    backup_files = amxd_dm_findf(pcm_get_dm(), "%s.BackupFile.", pcm_root_object());
    when_null(backup_files, exit);

    if(number_of_entries >= max_backup_entries) {
        amxc_llist_it_t* it = amxd_object_first_instance(backup_files);
        amxd_object_t* first_backup = amxc_container_of(it, amxd_object_t, it);

        when_null(first_backup, exit);
        filename = amxd_object_get_value(cstring_t, first_backup, "FileName", NULL);

        remove_file(pcm_get_store_path(true), filename);
        backup_file_del_instance(first_backup);
    }

exit:
    free(filename);
    return;
}

#undef ME