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
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <debug/sahtrace.h>
#include <debug/sahtrace_macros.h>

#include "dm_pcm.h"
#include "dm_pcm_event.h"
#include "dm_pcm_service.h"

#define ME "pcm"

static void set_controller(const char* backup_fle_type);
/**
 * @brief
 * Updates the PCM Controller acording to the Backup File type.
 * Called when a TR181 X_PRPL-COM_PersistentConfiguration.Config.BackupFileType
 * data model parameter is changed.
 *
 * @param event_name event name
 * @param event_data event data
 * @param priv private data associated with event subscription
 */
void _pcm_backup_file_type_changed(UNUSED const char* const event_name,
                                   const amxc_var_t* const event_data,
                                   UNUSED void* const priv) {
    const amxd_dm_t* dm = NULL;
    const char* backup_fle_type = NULL;

    SAH_TRACEZ_INFO(ME, "PCM config BackupFileType has been changed in TR-181 data model");
    when_null_trace(event_data, exit, ERROR, "Invalid event_data argument");
    dm = pcm_get_dm();
    when_null_trace(dm, exit, ERROR, "Cannot get PCM data model.");

    backup_fle_type = GETP_CHAR(event_data, "parameters.BackupFileType.to");
    set_controller(backup_fle_type);

exit:
    return;
}

void _max_backup_file_number_changed(UNUSED const char* const event_name,
                                     const amxc_var_t* const event_data,
                                     UNUSED void* const priv) {
    amxd_object_t* root_obj = NULL;
    int max_backup_number = -1;
    int number_of_entries = 0;

    when_null_trace(event_data, exit, ERROR, "Invalid event_data argument");
    max_backup_number = GETP_INT32(event_data, "parameters.MaxBackupFileNumberOfEntries.to");

    root_obj = amxd_dm_findf(pcm_get_dm(), "%s", pcm_root_object());

    when_null(root_obj, exit);
    number_of_entries = amxd_object_get_value(int32_t, root_obj, "BackupFileNumberOfEntries", NULL);

    while(number_of_entries > max_backup_number) {
        check_backup_file_limit(max_backup_number, number_of_entries);
        number_of_entries--;
    }

exit:
    return;
}

static void set_controller(const char* backup_fle_type) {
    amxd_trans_t transaction;
    amxd_trans_init(&transaction);

    when_null(backup_fle_type, exit);

    amxd_trans_select_pathf(&transaction, "%s", pcm_root_object());
    amxd_trans_set_attr(&transaction, amxd_tattr_change_prot, true);
    if(strcmp(backup_fle_type, "JSON") == 0) {
        amxd_trans_set_value(cstring_t, &transaction, "Controller", "mod-pcm-json");
    }
    if(strcmp(backup_fle_type, "XML") == 0) {
        amxd_trans_set_value(cstring_t, &transaction, "Controller", "mod-pcm-xml");
    }
    amxd_trans_apply(&transaction, pcm_get_dm());

exit:
    amxd_trans_clean(&transaction);
    return;
}
#undef ME