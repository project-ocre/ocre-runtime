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

Errors
------

.. doxygenstruct:: ocre_error
   :members:

.. doxygenenum:: ocre_error_code

Common
------

.. doxygenfile:: common.h

Runtime engine
--------------

.. doxygenfile:: vtable.h

Drivers of virtual files
------------------------

These are not in ``<ocre/ocre.h>``: include ``<ocre/vfs.h>``. :doc:`building/application/WritingDrivers`
explains how to write a driver with them.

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

What is special about a driver, for its member ``flags``:

.. doxygenenumvalue:: OCRE_VFS_REACHES_NOTHING
.. doxygenenumvalue:: OCRE_VFS_READ_ONLY

.. doxygenfunction:: ocre_vfs_register_driver
.. doxygenfunction:: ocre_vfs_option
.. doxygenfunction:: ocre_vfs_option_number
.. doxygenfunction:: ocre_vfs_context_workdir
.. doxygenfunction:: ocre_vfs_notify
.. doxygenfunction:: ocre_vfs_watch
.. doxygenfunction:: ocre_vfs_unwatch
.. doxygenfunction:: ocre_vfs_now

Command line
------------

These are not in ``<ocre/ocre.h>`` either. They run the commands of ``ocre`` in your own application: include
``<ocre/shell/shell.h>``, and link the ``OcreShell`` library.

.. doxygenstruct:: ocre_shell_io
   :members:

.. doxygenfunction:: ocre_shell

A Zephyr application can use this one instead, from ``<ocre/shell/zephyr.h>``:

.. doxygenfunction:: ocre_shell_zephyr

The command needs a server in the same application. It has the context with the containers:

.. doxygenfunction:: ocre_shell_zephyr_listen
.. doxygenfunction:: ocre_shell_zephyr_serve
