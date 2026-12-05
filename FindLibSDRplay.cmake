if(NOT LIBSDRPLAY_FOUND)

    find_path(LIBSDRPLAY_INCLUDE_DIRS NAMES sdrplay_api.h
        PATHS
        /usr/include
        /usr/local/include
    )

    find_library(LIBSDRPLAY_LIBRARIES NAMES sdrplay_api
        PATHS
        /usr/lib
        /usr/local/lib
    )

    if(LIBSDRPLAY_INCLUDE_DIRS AND LIBSDRPLAY_LIBRARIES)
        set(LIBSDRPLAY_FOUND TRUE CACHE INTERNAL "libsdrplay found")
        message(STATUS "Found libsdrplay: ${LIBSDRPLAY_INCLUDE_DIRS}, ${LIBSDRPLAY_LIBRARIES}")
    else()
        set(LIBSDRPLAY_FOUND FALSE CACHE INTERNAL "libsdrplay found")
        message(STATUS "libsdrplay not found.")
    endif(LIBSDRPLAY_INCLUDE_DIRS AND LIBSDRPLAY_LIBRARIES)

endif(NOT LIBSDRPLAY_FOUND)
