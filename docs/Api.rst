.. @copyright Copyright (c) contributors to Project Ocre,
   which has been established as Project Ocre a Series of LF Projects, LLC

   SPDX-License-Identifier: Apache-2.0

API reference
=============

This page is made from the comments in the public headers. Include all of them with ``<ocre/ocre.h>``.

Library
-------

.. doxygenfile:: library.h

Context
-------

.. doxygenstruct:: ocre_context
   :members:

.. doxygenfile:: context.h

Container
---------

.. doxygenstruct:: ocre_container
   :members:

.. doxygenfile:: container.h

Common
------

.. doxygenfile:: common.h

Runtime engine
--------------

.. doxygenfile:: vtable.h

Drivers of virtual files
------------------------

These are not in ``<ocre/ocre.h>``: include ``<ocre/vfs.h>``. :doc:`vfs/WritingDrivers` explains how to write a driver with them.

**This interface is experimental:** it can still change in a later version of Ocre.

.. doxygenstruct:: ocre_vfs_driver
   :members:

.. doxygenstruct:: ocre_vfs_file
   :members:

.. doxygenstruct:: ocre_vfs_stat
   :members:

.. doxygenenum:: ocre_vfs_type

What can be done with a file. These are used to open and to poll it:

.. doxygenenumvalue:: OCRE_VFS_READ
.. doxygenenumvalue:: OCRE_VFS_WRITE
.. doxygenenumvalue:: OCRE_VFS_HANGUP
.. doxygenenumvalue:: OCRE_VFS_CREATE
.. doxygenenumvalue:: OCRE_VFS_TRUNC
.. doxygenenumvalue:: OCRE_VFS_APPEND

.. doxygenfunction:: ocre_vfs_register_driver
.. doxygenfunction:: ocre_vfs_option
.. doxygenfunction:: ocre_vfs_option_number
.. doxygenfunction:: ocre_vfs_context_workdir
.. doxygenfunction:: ocre_vfs_notify
.. doxygenfunction:: ocre_vfs_watch
.. doxygenfunction:: ocre_vfs_unwatch
.. doxygenfunction:: ocre_vfs_now

Virtual files for a runtime engine
----------------------------------

A :doc:`custom runtime engine <CustomRuntime>` uses these functions to serve the virtual files of its container. They
are in ``<ocre/vfs_container.h>``. This interface is experimental too.

.. doxygenenum:: ocre_vfs_place

.. doxygenstruct:: ocre_vfs_waker
   :members:

.. doxygendefine:: OCRE_VFS_FOREVER

.. doxygenfunction:: ocre_vfs_create
.. doxygenfunction:: ocre_vfs_destroy
.. doxygenfunction:: ocre_vfs_directory
.. doxygenfunction:: ocre_vfs_start
.. doxygenfunction:: ocre_vfs_interrupt
.. doxygenfunction:: ocre_vfs_wake
.. doxygenfunction:: ocre_vfs_join
.. doxygenfunction:: ocre_vfs_find
.. doxygenfunction:: ocre_vfs_child
.. doxygenfunction:: ocre_vfs_has_child

.. The structure ocre_vfs_stat has the same name as this function, and the reference can only have one of them. So this
   one is written here as text.

``int ocre_vfs_stat(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path, struct ocre_vfs_stat *st)``
   Get information about a path inside a mount, without opening it

.. doxygenfunction:: ocre_vfs_readdir
.. doxygenfunction:: ocre_vfs_open
.. doxygenfunction:: ocre_vfs_accept
.. doxygenfunction:: ocre_vfs_close
.. doxygenfunction:: ocre_vfs_get
.. doxygenfunction:: ocre_vfs_put
.. doxygenfunction:: ocre_vfs_read
.. doxygenfunction:: ocre_vfs_write
.. doxygenfunction:: ocre_vfs_shutdown
.. doxygenfunction:: ocre_vfs_truncate
.. doxygenfunction:: ocre_vfs_file_stat
.. doxygenfunction:: ocre_vfs_poll
.. doxygenfunction:: ocre_vfs_generation
.. doxygenfunction:: ocre_vfs_wait
.. doxygenfunction:: ocre_vfs_set_waker
.. doxygenfunction:: ocre_vfs_wait_begin
.. doxygenfunction:: ocre_vfs_wait_end

Command line
------------

These are not in ``<ocre/ocre.h>`` either. They run the commands of ``ocre`` in your own application: include
``<ocre/shell/shell.h>``, and link the ``OcreShell`` library.

.. doxygenstruct:: ocre_shell_io
   :members:

.. doxygenfunction:: ocre_shell

A Zephyr application can use this one instead, from ``<ocre/shell/zephyr.h>``:

.. doxygenfunction:: ocre_shell_zephyr
