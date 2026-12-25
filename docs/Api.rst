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

These are not in ``<ocre/ocre.h>``: include ``<ocre/vfs.h>``.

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
