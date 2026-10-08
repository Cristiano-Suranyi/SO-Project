#define _XOPEN_SOURCE 700

#include "filesystem.h"

#include <sys/stat.h>
#include <fcntl.h>
#include <limits.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>

#include <dirent.h>

int path_exists(const char *path){
  struct stat st;

  if (stat(path, &st) != 0)
    return 0;

  return S_ISDIR(st.st_mode);
}

int file_exists(const char *path){
  struct stat st;

  if (stat(path, &st) != 0)
    return 0;

  return S_ISREG(st.st_mode);
}

int absolute_path(const char *path, char *buffer, size_t size){
  char *resolved = realpath(path, NULL);

  if (resolved == NULL)
    return 1;

  if (strlen(resolved) >= size) {
    free(resolved);
    return 1;
  }

  strcpy(buffer, resolved);

  free(resolved);
  return 0;
}

int listFiles(const char *input_Dir, const char *typeFile, char ***files){
  DIR *dir = opendir(input_Dir);
  if (dir < 0){return 0;}
  
  struct dirent *current;
  int count = 0;
  int lenTypeFile = strlen(typeFile);

  while((current = readdir(dir)) != NULL){
    // Ignorar "." (diretoria atual) e ".." (diretoria pai)
    if(strcmp(current->d_name, ".") == 0 || strcmp(current->d_name, "..") == 0) {
      continue;
    }
    
    int lenCurrent = strlen(current->d_name);
    if(lenCurrent - lenTypeFile <=0 ){continue;}// tem de ser pelo menos a.conf

    if(strcmp(current->d_name + (lenCurrent - lenTypeFile) ,typeFile) != 0){continue;}

    count++;

    char **tmp = realloc(files, count * sizeof(char *));
      if (!tmp) {
        // Tratar falha de memória se necessário
        break;
      }
    *files=tmp;

    (*files)[count - 1] = strdup(current->d_name);

  }

}





