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
#include <amxd/amxd_dm.h>
#include <amxd/amxd_object.h>
#include <amxd/amxd_object_event.h>
#include <amxd/amxd_transaction.h>
#include <amxd/amxd_action.h>
#include <debug/sahtrace.h>
#include <debug/sahtrace_macros.h>

#include <fcntl.h>
#include <stdio.h>
#include <errno.h>

#include <sys/stat.h>
#include <unistd.h>
#include <string.h>
#include <debug/sahtrace.h>
#include "fs_utils.h"
#include <dirent.h>

#if defined(CONFIG_SAH_AMX_PCM_TARBALL) && CONFIG_SAH_AMX_PCM_TARBALL
#include <libtar.h>
#endif

#ifdef ME
#undef ME
#endif

#define ME "pcm"

amxc_llist_t* files_from_path(const char* path) {
    DIR* d = NULL;
    struct dirent* dir = NULL;
    amxc_llist_t* directories = NULL;
    int num_of_lines = 0;

    amxc_llist_new(&directories);

    d = opendir(path);
    when_null_trace(d, fail, ERROR, "Unable to read directory %s", path);

    while((dir = readdir(d)) != NULL) {
        if((strstr(dir->d_name, ".json") != NULL) || (strstr(dir->d_name, ".xml") != NULL) ||
           (strstr(dir->d_name, ".encrypt") != NULL)) {
            amxc_llist_add_string(directories, dir->d_name);
        }
    }
    closedir(d);

    num_of_lines = amxc_llist_size(directories);
    when_true_trace(num_of_lines == 0, fail, WARNING, "Empty directory %s", path);

    return directories;

fail:
    amxc_llist_delete(&directories, amxc_string_list_it_free);
    directories = NULL;
    return directories;
}

bool directory_exist(const char* path) {
    struct stat path_stat;
    bool exist = false;
    memset(&path_stat, 0, sizeof(struct stat));

    when_str_empty(path, exit);
    when_true((-1 == stat(path, &path_stat)), exit);

    exist = S_ISDIR(path_stat.st_mode);

exit:
    return exist;
}

bool file_exist(const char* filename) {
    struct stat file_stat;
    bool exist = false;
    memset(&file_stat, 0, sizeof(struct stat));

    when_str_empty(filename, exit);
    exist = (stat(filename, &file_stat) != -1);

exit:
    return exist;
}

int remove_file(const char* path, const char* filename) {
    int rc = -1;
    amxc_string_t fullpath;

    amxc_string_init(&fullpath, 0);

    when_str_empty_trace(filename, exit, ERROR, "filename is empty");
    when_str_empty_trace(path, exit, ERROR, "path is empty");

    when_false_trace(directory_exist(path), exit, ERROR, "Directory does not exist");
    amxc_string_appendf(&fullpath, "%s/%s", path, filename);
    when_false_trace(file_exist(amxc_string_get(&fullpath, 0)), exit, ERROR, "File does not exist: %s", amxc_string_get(&fullpath, 0));

    rc = remove(amxc_string_get(&fullpath, 0));
exit:
    amxc_string_clean(&fullpath);
    return rc;
}

amxd_status_t mkdir_p(const char* path) {
    amxd_status_t rc = amxd_status_unknown_error;
    amxc_string_t current_path;
    amxc_string_t initial_path;
    amxc_llist_t dir_levels;

    amxc_string_init(&current_path, 0);
    amxc_string_init(&initial_path, 0);
    amxc_llist_init(&dir_levels);

    when_str_empty(path, exit);
    amxc_string_set(&initial_path, path);

    when_failed((AMXC_STRING_SPLIT_OK != amxc_string_split_to_llist(&initial_path, &dir_levels, '/')), exit);

    amxc_llist_for_each(iter, &dir_levels) {
        amxc_string_t* current_level = amxc_container_of(iter, amxc_string_t, it);
        const char* c_path = NULL;
        when_null(current_level, exit);
        amxc_string_appendf(&current_path, "/%s", amxc_string_get(current_level, 0));
        c_path = amxc_string_get(&current_path, 0);
        if(!directory_exist(c_path)) {
            SAH_TRACEZ_INFO(ME, "Directory %s not exist create it", c_path);
            when_failed(mkdir(c_path, 0775), exit);
        }
    }

    rc = amxd_status_ok;
exit:
    amxc_string_clean(&current_path);
    amxc_string_clean(&initial_path);
    amxc_llist_clean(&dir_levels, amxc_string_list_it_free);

    return rc;
}


bool pcm_tar_create(const char* path, const char* file_name) {
    bool ret = true;
    SAH_TRACEZ_INFO(ME, "Create a tarball with the files located in the directory %s/%s", path, file_name);

#if defined(CONFIG_SAH_AMX_PCM_TARBALL) && CONFIG_SAH_AMX_PCM_TARBALL

    amxc_string_t tarfile;
    TAR* t = NULL;
    amxc_llist_t* directories = NULL;

    when_str_empty_status(path, exit, ret = false);
    when_str_empty_status(file_name, exit, ret = false);
    SAH_TRACE_INFO("Creating tarball of the directory '%s' ", path);

    if(!directory_exist(path)) {
        SAH_TRACE_ERROR("Directory %s does not exist", path);
        ret = false;
        goto exit;
    }

    directories = files_from_path(path);
    when_null_status(directories, exit, ret = false);

    amxc_string_init(&tarfile, 0);
    amxc_string_set(&tarfile, path);
    amxc_string_appendf(&tarfile, "/%s", file_name);

    if(tar_open(&t, amxc_string_get(&tarfile, 0), NULL, O_WRONLY | O_CREAT, 0644, TAR_GNU) == -1) {
        SAH_TRACEZ_ERROR(ME, "tar_open(): '%s'", strerror(errno));
        ret = false;
        goto free;
    }

    amxc_llist_for_each(iter, directories) {
        amxc_string_t* file = amxc_container_of(iter, amxc_string_t, it);
        amxc_string_t fful_path;
        amxc_string_init(&fful_path, 0);
        amxc_string_copy(&fful_path, file);
        amxc_string_prependf(&fful_path, "%s/", path);

        const char* file_str = amxc_string_get(file, 0);
        const char* fful_path_str = amxc_string_get(&fful_path, 0);

        if(tar_append_file(t, fful_path_str, file_str) != 0) {
            SAH_TRACEZ_ERROR(ME, "tar_append_file(%s): '%s'", file_str, strerror(errno));
            amxc_string_clean(&fful_path);
            ret = false;
            goto free;
        }

        if(remove(fful_path_str) != 0) {
            SAH_TRACEZ_ERROR(ME, "Failed to delete %s", fful_path_str);
        }
        amxc_string_clean(&fful_path);
    }

    if(tar_append_eof(t) != 0) {
        SAH_TRACEZ_ERROR(ME, "tar_append_eof(): %s\n", strerror(errno));
        ret = false;
    }

free:
    amxc_string_clean(&tarfile);
    amxc_llist_delete(&directories, amxc_string_list_it_free);

    if(t && (tar_close(t) != 0)) {
        SAH_TRACEZ_ERROR(ME, "tar_close(): '%s'", strerror(errno));
        ret = false;
    }

exit:
#endif
    return ret;
}

bool pcm_tar_extract(const char* path, const char* file_name) {
    bool ret = true;
    SAH_TRACEZ_INFO(ME, "Extarct tar files located in the directory %s/%s", path, file_name);

#if defined(CONFIG_SAH_AMX_PCM_TARBALL) && CONFIG_SAH_AMX_PCM_TARBALL
    TAR* t = NULL;
    amxc_string_t tarfile;
    const char* tarfile_str = NULL;

    when_str_empty_status(path, exit, ret = false);
    when_str_empty_status(file_name, exit, ret = false);

    amxc_string_init(&tarfile, 0);
    amxc_string_set(&tarfile, path);
    amxc_string_appendf(&tarfile, "/%s", file_name);
    tarfile_str = amxc_string_get(&tarfile, 0);

    if(!file_exist(tarfile_str)) {
        SAH_TRACEZ_ERROR(ME, "File %s does not exist", tarfile_str);
        ret = false;
        goto free;
    }

    SAH_TRACEZ_INFO(ME, "Extracting tarfile %s ", tarfile_str);

    if(tar_open(&t, tarfile_str, NULL, O_RDONLY, 0644, TAR_GNU) == -1) {
        SAH_TRACEZ_ERROR(ME, "tar_open(): '%s'", strerror(errno));
        ret = false;
        goto free;
    }

    if(tar_extract_all(t, (char*) path) != 0) {
        SAH_TRACEZ_ERROR(ME, "tar_extract_all(): '%s'", strerror(errno));
        ret = false;
        goto free;
    }

free:
    amxc_string_clean(&tarfile);
    if(t && (tar_close(t) != 0)) {
        SAH_TRACE_ERROR("tar_close(): '%s'", strerror(errno));
        ret = false;
    }
exit:
#endif
    return ret;
}

#undef ME